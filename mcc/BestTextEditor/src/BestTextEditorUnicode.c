/*
 * BestTextEditor - characters outside the system codeset
 *
 * The Amiga font draws every character the system codeset has. A character
 * it lacks (Japanese, Chinese, Korean, Cyrillic or Greek on a Latin-1
 * system...) is drawn from:
 *
 *   any platform        a bitmap font made by the TrueType converter of
 *                       BestTextEditor.mcp: FONTS:<name>/<size>.unicode
 *                       next to the Amiga font of the same name, drawn
 *                       with BltTemplate, needing no font engine at all
 *   AmigaOS 4           also an outline font through diskfont's bullet API
 *                       (OpenOutlineFont, OT_GlyphCode_32, OT_GlyphMap), as
 *                       its ASL font requester offers them
 *
 * Each such character gets a slot in the object's table (RTEData.uni) and
 * its glyph in the paragraph becomes RTE_G_UNI | slot. The slot keeps the
 * code points of the cluster, which font of the fallback list draws it and
 * its advance with the text and the code font, so layout and cursor
 * movement never ask a font twice for the same character. When no font has
 * it the slot is drawn and measured as the usual box.
 *
 * The fallback list for a character is: the .unicode file of the text (or
 * code) font itself, then the Unicode font from the preferences, then (OS4)
 * outline fonts that are often installed, then every other converted font
 * in FONTS: (those made in the text size first). A bitmap font has a
 * character when its index lists it; an outline font when the character
 * does not render as the font's missing glyph box.
 *
 * .unicode file (big endian):
 *   0  "BTEU", UWORD version 1, UWORD pixel size
 *   8  UWORD pixels above the baseline, UWORD 0, ULONG count
 *   16 count x (ULONG code point, ULONG offset), sorted by code point
 *   then per character at its offset: WORD left bearing, WORD top (from the
 *   baseline, negative above it), UWORD width, UWORD height, WORD advance,
 *   UWORD bytes per row (even), and the 1 bit rows.
 */
#include <exec/memory.h>
#include <graphics/gfx.h>
#include <graphics/rastport.h>
#include <graphics/text.h>
#include <graphics/view.h>
#include <intuition/screens.h>
#include <dos/dos.h>
#include <dos/dosasl.h>
#include <exec/semaphores.h>
#include <proto/dos.h>
#include <proto/exec.h>
#include <proto/graphics.h>
#include <proto/muimaster.h>
#include <string.h>
#include "BestTextEditorPrivate.h"

#if defined(__AMIGAOS4__)
#include <diskfont/diskfont.h>
#include <diskfont/diskfonttag.h>
#include <diskfont/glyph.h>
#include <diskfont/oterrors.h>
#include <proto/diskfont.h>
#endif

#if defined(__AMIGAOS4__)
/*
 * Outline fonts tried, in order, after the Unicode font of the preferences
 * (.otag names in FONTS:). Ideographic scripts look for a CJK font first,
 * everything else for a proportional font with wide coverage first, since
 * CJK fonts draw Cyrillic and Greek full width.
 */
static const char *const rteUniFamiliesCJK[] = {
    "IPAGothic", "IPAPGothic", "NotoSansCJKjp", "DroidSansFallback",
    "Arial Unicode MS", "DejaVuSans", "DejaVu Sans", NULL};
static const char *const rteUniFamiliesOther[] = {
    "DejaVuSans", "DejaVu Sans", "NotoSans", "Arial Unicode MS", "IPAPGothic",
    "IPAGothic", "DroidSansFallback", NULL};
#else
static const char *const rteUniNoFamilies[] = {NULL};
#define rteUniFamiliesCJK rteUniNoFamilies
#define rteUniFamiliesOther rteUniNoFamilies
#endif

static BOOL rteUniIsCJK(ULONG c);

/* ------------------------------------------------------------------------ */
/* Library                                                                   */
/* ------------------------------------------------------------------------ */

/*
 * Bitmap fonts are read-only once loaded, so one copy serves every object
 * of every program; the list is shared by the library and guarded by a
 * semaphore.
 */
struct RTEBitmapFont {
    struct MinNode node;
    ULONG refs;
    UBYTE *data;
    ULONG size;
    ULONG count;
    char path[1]; /* allocated to fit */
};

static struct MinList rteBitmapFonts;
static struct SignalSemaphore rteBitmapLock;

/*
 * Every converted font in FONTS:, for the fallback after the chosen Unicode
 * font: one node per <name>/<size>.unicode file. Shared by the library,
 * guarded by rteBitmapLock, and read again when an object is set up if it
 * is a few seconds old, so a font converted meanwhile is found.
 */
struct RTEUniCatEntry {
    struct MinNode node;
    UWORD size;
    UWORD nameOff; /* the font name: path + nameOff, nameLen bytes */
    UWORD nameLen;
    char path[1];  /* allocated to fit */
};

static struct MinList rteUniCatalog;
static struct DateStamp rteUniCatalogTime;
static BOOL rteUniCatalogRead;

void rteUniInitLibrary(void) {
    NewList((struct List *)&rteBitmapFonts);
    NewList((struct List *)&rteUniCatalog);
    InitSemaphore(&rteBitmapLock);
}

static void rteUniFreeCatalog(void) {
    struct RTEUniCatEntry *e;
    while ((e = (struct RTEUniCatEntry *)RemHead(
                (struct List *)&rteUniCatalog)) != NULL)
        FreeVec(e);
}

void rteUniFreeLibrary(void) {
    struct RTEBitmapFont *bf;
    while ((bf = (struct RTEBitmapFont *)RemHead(
                (struct List *)&rteBitmapFonts)) != NULL) {
        FreeVec(bf->data);
        FreeVec(bf);
    }
    rteUniFreeCatalog();
}

/**
 * Characters get slots whether or not a font engine is installed, since a
 * converted bitmap font may draw them
 */
BOOL rteUniAvailable(void) { return TRUE; }

/** TRUE when outline fonts can be used (diskfont V50, AmigaOS 4) */
static BOOL rteUniEngine(void) {
#if defined(__AMIGAOS4__)
    return DiskfontBase != NULL && DiskfontBase->lib_Version >= 50;
#else
    return FALSE;
#endif
}

static ULONG rteGet32(const UBYTE *p) {
    return ((ULONG)p[0] << 24) | ((ULONG)p[1] << 16) | ((ULONG)p[2] << 8) |
           p[3];
}

static UWORD rteGet16(const UBYTE *p) { return (UWORD)((p[0] << 8) | p[1]); }

/** Size of an open file, or -1; the file position is left at the start */
static LONG rteFileSize(BPTR fh) {
#if defined(__AMIGAOS4__)
    /* AmigaOS 4's DOS interface has no Seek() */
    int64 size = GetFileSize(fh);
    return size < 0 || size > 0x7fffffffLL ? -1 : (LONG)size;
#else
    if (Seek(fh, 0, OFFSET_END) < 0)
        return -1;
    return Seek(fh, 0, OFFSET_BEGINNING);
#endif
}

/** Load (or share) a .unicode file; NULL when it is missing or bad */
static struct RTEBitmapFont *rteBitmapOpen(CONST_STRPTR path) {
    struct RTEBitmapFont *bf;
    ULONG plen = strlen((const char *)path);
    BPTR fh;
    LONG len;

    ObtainSemaphore(&rteBitmapLock);
    for (bf = (struct RTEBitmapFont *)rteBitmapFonts.mlh_Head;
         bf->node.mln_Succ != NULL;
         bf = (struct RTEBitmapFont *)bf->node.mln_Succ) {
        if (strcmp(bf->path, (const char *)path) == 0) {
            bf->refs++;
            ReleaseSemaphore(&rteBitmapLock);
            return bf;
        }
    }
    bf = NULL;
    if ((fh = Open((STRPTR)path, MODE_OLDFILE)) != 0) {
        if ((len = rteFileSize(fh)) >= 16 &&
            (bf = AllocVec(sizeof(*bf) + plen, MEMF_ANY | MEMF_CLEAR)) !=
                NULL) {
            bf->data = AllocVec(len, MEMF_ANY);
            bf->size = (ULONG)len;
            if (bf->data == NULL || Read(fh, bf->data, len) != len ||
                bf->data[0] != 'B' || bf->data[1] != 'T' ||
                bf->data[2] != 'E' || bf->data[3] != 'U' ||
                rteGet16(bf->data + 4) != 1 ||
                (bf->count = rteGet32(bf->data + 12)) > (bf->size - 16) / 8) {
                if (bf->data != NULL)
                    FreeVec(bf->data);
                FreeVec(bf);
                bf = NULL;
            }
        }
        Close(fh);
    }
    if (bf != NULL) {
        CopyMem((APTR)path, bf->path, plen + 1);
        bf->refs = 1;
        AddTail((struct List *)&rteBitmapFonts, (struct Node *)bf);
    }
    ReleaseSemaphore(&rteBitmapLock);
    return bf;
}

static void rteBitmapClose(struct RTEBitmapFont *bf) {
    ObtainSemaphore(&rteBitmapLock);
    if (--bf->refs == 0) {
        Remove((struct Node *)bf);
        FreeVec(bf->data);
        FreeVec(bf);
    }
    ReleaseSemaphore(&rteBitmapLock);
}

/** A character's record in a bitmap font, or NULL when it has none */
static const UBYTE *rteBitmapGlyph(struct RTEBitmapFont *bf, ULONG cp) {
    LONG lo = 0, hi = (LONG)bf->count - 1;
    while (lo <= hi) {
        LONG mid = (lo + hi) / 2;
        const UBYTE *e = bf->data + 16 + mid * 8;
        ULONG c = rteGet32(e);
        if (c == cp) {
            ULONG off = rteGet32(e + 4);
            const UBYTE *g;
            if (off + 12 > bf->size)
                return NULL;
            g = bf->data + off;
            /* the rows must lie inside the file */
            if (off + 12 + (ULONG)rteGet16(g + 10) * rteGet16(g + 6) >
                bf->size)
                return NULL;
            return g;
        }
        if (c < cp)
            lo = mid + 1;
        else
            hi = mid - 1;
    }
    return NULL;
}

/* ------------------------------------------------------------------------ */
/* Converted fonts in FONTS:                                                 */
/* ------------------------------------------------------------------------ */

#define RTE_CAT_PATH 256

/** Add a .unicode file found by the pattern to the catalog */
static void rteUniCatalogAdd(CONST_STRPTR path) {
    ULONG len = strlen((const char *)path), i, slash = len, colon = 0, dot;
    struct RTEUniCatEntry *e;
    UWORD size = 0;

    for (i = 0; i < len; i++) {
        if (path[i] == '/')
            slash = i;
        else if (path[i] == ':')
            colon = i + 1;
    }
    if (slash >= len || len < 9)
        return;
    /* "<size>.unicode" after the last slash */
    dot = len - 8;
    for (i = slash + 1; i < dot; i++) {
        if (path[i] < '0' || path[i] > '9')
            return;
        size = (UWORD)(size * 10 + (path[i] - '0'));
    }
    if (size == 0 || slash <= colon)
        return;
    /* the font name is the directory: after the last ':' or '/' before it */
    for (i = slash; i > colon; i--)
        if (path[i - 1] == '/')
            break;
    e = AllocVec(sizeof(*e) + len, MEMF_ANY | MEMF_CLEAR);
    if (e == NULL)
        return;
    CopyMem((APTR)path, e->path, len + 1);
    e->size = size;
    e->nameOff = (UWORD)i;
    e->nameLen = (UWORD)(slash - i);
    AddTail((struct List *)&rteUniCatalog, (struct Node *)e);
}

/** Read the catalog again if it is a few seconds old (called on setup) */
static void rteUniRefreshCatalog(void) {
    struct DateStamp now;
    struct AnchorPath *ap;
    LONG age, rc;

    DateStamp(&now);
    ObtainSemaphore(&rteBitmapLock);
    age = (now.ds_Days - rteUniCatalogTime.ds_Days) * 24 * 60 * 60 +
          (now.ds_Minute - rteUniCatalogTime.ds_Minute) * 60 +
          (now.ds_Tick - rteUniCatalogTime.ds_Tick) / TICKS_PER_SECOND;
    if (rteUniCatalogRead && age >= 0 && age < 5) {
        ReleaseSemaphore(&rteBitmapLock);
        return;
    }
    rteUniFreeCatalog();
    rteUniCatalogRead = TRUE;
    rteUniCatalogTime = now;
#if defined(__AMIGAOS4__)
    {
        struct TagItem tags[2];
        tags[0].ti_Tag = ADO_Strlen;
        tags[0].ti_Data = RTE_CAT_PATH;
        tags[1].ti_Tag = TAG_END;
        ap = AllocDosObject(DOS_ANCHORPATH, tags);
    }
#else
    ap = AllocVec(sizeof(struct AnchorPath) + RTE_CAT_PATH, MEMF_ANY | MEMF_CLEAR);
    if (ap != NULL)
        ap->ap_Strlen = RTE_CAT_PATH;
#endif
    if (ap != NULL) {
        for (rc = MatchFirst((STRPTR) "FONTS:#?/#?.unicode", ap); rc == 0;
             rc = MatchNext(ap)) {
#if defined(__AMIGAOS4__)
            rteUniCatalogAdd((CONST_STRPTR)ap->ap_Buffer);
#else
            rteUniCatalogAdd((CONST_STRPTR)ap->ap_Buf);
#endif
        }
        MatchEnd(ap);
#if defined(__AMIGAOS4__)
        FreeDosObject(DOS_ANCHORPATH, ap);
#else
        FreeVec(ap);
#endif
    }
    ReleaseSemaphore(&rteBitmapLock);
}

/** TRUE when a catalog entry is the font called name (len bytes) */
static BOOL rteUniCatIs(struct RTEUniCatEntry *e, CONST_STRPTR name,
                        ULONG len) {
    ULONG i;
    if (name == NULL || e->nameLen != len)
        return FALSE;
    for (i = 0; i < len; i++) {
        UBYTE a = e->path[e->nameOff + i], b = name[i];
        if (a >= 'A' && a <= 'Z')
            a += 32;
        if (b >= 'A' && b <= 'Z')
            b += 32;
        if (a != b)
            return FALSE;
    }
    return TRUE;
}

/**
 * The k-th converted font to fall back on at pixel size px: first those
 * made in that size, then for each other font the size closest to it,
 * within a few pixels so the characters still fit the line. Fonts already
 * in the list (skip1, skip2: names without ".font") are left out.
 * @return FALSE when there is no k-th font
 */
static BOOL rteUniAutoPath(UWORD k, UWORD px, CONST_STRPTR skip1,
                           ULONG skip1Len, CONST_STRPTR skip2, ULONG skip2Len,
                           char *out, ULONG outSize) {
    struct RTEUniCatEntry *e, *f;
    BOOL found = FALSE;
    UWORD pass;

    ObtainSemaphore(&rteBitmapLock);
    for (pass = 0; pass < 2 && !found; pass++) {
        for (e = (struct RTEUniCatEntry *)rteUniCatalog.mlh_Head;
             e->node.mln_Succ != NULL && !found;
             e = (struct RTEUniCatEntry *)e->node.mln_Succ) {
            struct RTEUniCatEntry *best = NULL;
            LONG bestDist = 0x7fff;
            BOOL seen = FALSE;
            if (rteUniCatIs(e, skip1, skip1Len) ||
                rteUniCatIs(e, skip2, skip2Len))
                continue;
            if (pass == 0) {
                if (e->size != px)
                    continue;
                best = e;
            } else {
                /* each font once: at its first entry, if it has no
                 * entry in the size itself */
                for (f = (struct RTEUniCatEntry *)rteUniCatalog.mlh_Head;
                     f != e; f = (struct RTEUniCatEntry *)f->node.mln_Succ)
                    if (rteUniCatIs(f, e->path + e->nameOff, e->nameLen))
                        seen = TRUE;
                if (seen)
                    continue;
                for (f = e; f->node.mln_Succ != NULL;
                     f = (struct RTEUniCatEntry *)f->node.mln_Succ) {
                    LONG d;
                    if (!rteUniCatIs(f, e->path + e->nameOff, e->nameLen))
                        continue;
                    if (f->size == px) {
                        best = NULL; /* used in the first pass */
                        bestDist = -1;
                        break;
                    }
                    d = f->size > px ? f->size - px : px - f->size;
                    /* a little larger, or up to a third smaller */
                    if ((f->size > px && d > 2) || (f->size < px && d * 3 > px))
                        continue;
                    if (d < bestDist) {
                        bestDist = d;
                        best = f;
                    }
                }
            }
            if (best == NULL)
                continue;
            if (k-- == 0) {
                ULONG len = strlen(best->path);
                if (len < outSize) {
                    CopyMem(best->path, out, len + 1);
                    found = TRUE;
                }
                break;
            }
        }
    }
    ReleaseSemaphore(&rteBitmapLock);
    return found;
}

/* ------------------------------------------------------------------------ */
/* Slots                                                                     */
/* ------------------------------------------------------------------------ */

static UWORD rteUniHashOf(const ULONG *cp, ULONG n) {
    ULONG h = n, i;
    for (i = 0; i < n; i++)
        h = h * 31 + cp[i];
    return (UWORD)((h ^ (h >> 8) ^ (h >> 16)) & (RTE_UNI_HASH - 1));
}

/**
 * The glyph for a cluster that nothing else can draw: a slot of the
 * object's table, or RTE_G_MISSING when there is no engine, the cluster is
 * an emoji sequence or the table is full.
 */
UWORD rteUniLookup(struct RTEData *data, CONST_STRPTR text, ULONG len) {
    ULONG cp[RTE_UNI_MAXCP];
    ULONG n = 0, i = 0;
    UWORD h, s;
    struct RTEUniGlyph *g;

    if (!rteUniAvailable())
        return RTE_G_MISSING;
    while (i < len) {
        ULONG c;
        ULONG m = rteDecodeUTF8(text + i, len - i, &c);
        if (m == 0)
            break;
        i += m;
        /* variation selectors only pick text or emoji presentation */
        if ((c >= 0xfe00 && c <= 0xfe0f) || (c >= 0xe0100 && c <= 0xe01ef))
            continue;
        /* joined emoji sequences and tags need an emoji font */
        if (c == 0x200d || (c >= 0xe0020 && c <= 0xe007f))
            return RTE_G_MISSING;
        if (n == RTE_UNI_MAXCP)
            break; /* the base and its first marks are drawn */
        cp[n++] = c;
    }
    if (n == 0)
        return RTE_G_MISSING;

    if (data->uni != NULL) {
        h = rteUniHashOf(cp, n);
        for (s = data->uniHash[h]; s != RTE_UNI_NONE; s = data->uni[s].next) {
            g = &data->uni[s];
            if (g->n == n && memcmp(g->cp, cp, n * sizeof(ULONG)) == 0)
                return (UWORD)(RTE_G_UNI | s);
        }
    }
    if (data->uniCount >= RTE_UNI_MAX)
        return RTE_G_MISSING;
    if (data->uniCount >= data->uniCap) {
        UWORD cap = data->uniCap == 0 ? 64 : data->uniCap * 2;
        struct RTEUniGlyph *t;
        if (cap > RTE_UNI_MAX)
            cap = RTE_UNI_MAX;
        t = AllocVec(cap * sizeof(struct RTEUniGlyph), MEMF_ANY);
        if (t == NULL)
            return RTE_G_MISSING;
        if (data->uni != NULL) {
            CopyMem(data->uni, t, data->uniCount * sizeof(struct RTEUniGlyph));
            FreeVec(data->uni);
        } else {
            for (i = 0; i < RTE_UNI_HASH; i++)
                data->uniHash[i] = RTE_UNI_NONE;
        }
        data->uni = t;
        data->uniCap = cap;
    }
    h = rteUniHashOf(cp, n);
    s = data->uniCount++;
    g = &data->uni[s];
    memset(g, 0, sizeof(*g));
    CopyMem(cp, g->cp, n * sizeof(ULONG));
    g->n = (UBYTE)n;
    g->set = rteUniIsCJK(cp[0]) ? RTE_UNI_SET_CJK : RTE_UNI_SET_OTHER;
    g->adv[0] = g->adv[1] = -1;
    g->font[0] = g->font[1] = RTE_UNI_FONT_UNKNOWN;
    g->next = data->uniHash[h];
    data->uniHash[h] = s;
    return (UWORD)(RTE_G_UNI | s);
}

void rteUniFreeTable(struct RTEData *data) {
    if (data->uni != NULL)
        FreeVec(data->uni);
    data->uni = NULL;
    data->uniCount = data->uniCap = 0;
}

/* ------------------------------------------------------------------------ */
/* Fonts                                                                     */
/* ------------------------------------------------------------------------ */

static void rteUniCloseFonts(struct RTEData *data) {
    UWORD set, size, i;
    for (set = 0; set < 2; set++) {
        for (size = 0; size < 2; size++) {
            for (i = 0; i < RTE_UNI_CHAIN; i++) {
                struct RTEUniFont *f = &data->uniFonts[set][size][i];
                if (f->state == RTE_UF_OPEN && f->font != NULL) {
                    if (f->kind == RTE_UFK_BITMAP)
                        rteBitmapClose((struct RTEBitmapFont *)f->font);
#if defined(__AMIGAOS4__)
                    else
                        CloseOutlineFont((struct OutlineFont *)f->font, NULL);
#endif
                }
                memset(f, 0, sizeof(*f));
            }
        }
    }
}

/**
 * Called from rteSetupFonts(): the pixel sizes follow the text and the code
 * font, and the fonts open on first use. Cached advances are dropped.
 */
void rteUniSetup(struct RTEData *data, Object *obj) {
    UWORD i, size0, size1;

    size0 = data->font != NULL ? data->font->tf_YSize : 0;
    size1 = data->codeFont != NULL ? data->codeFont->tf_YSize : size0;
    (void)obj;
    rteUniCloseFonts(data);
    rteUniRefreshCatalog();
    data->uniSize[0] = size0;
    data->uniSize[1] = size1;
    for (i = 0; i < data->uniCount; i++) {
        data->uni[i].adv[0] = data->uni[i].adv[1] = -1;
        data->uni[i].font[0] = data->uni[i].font[1] = RTE_UNI_FONT_UNKNOWN;
    }
}

void rteUniCleanup(struct RTEData *data) {
    rteUniCloseFonts(data);
    data->uniSize[0] = data->uniSize[1] = 0;
}

#if defined(__AMIGAOS4__)
/** Open an outline font by name, with or without ".font" and a size */
static struct OutlineFont *rteUniOpenOutline(CONST_STRPTR spec, UWORD size) {
    char name[72];
    ULONG n = 0;
    struct OutlineFont *olf;
    struct TagItem tags[3];

    while (spec[n] != '\0' && spec[n] != '/' && n < sizeof(name) - 1) {
        name[n] = spec[n];
        n++;
    }
    name[n] = '\0';
    if (n == 0)
        return NULL;
    olf = OpenOutlineFont((STRPTR)name, NULL, OFF_OPEN);
    if (olf == NULL)
        return NULL;
    /* at 72 dpi a point is a pixel, so the em is the Amiga font's height */
    tags[0].ti_Tag = OT_DeviceDPI;
    tags[0].ti_Data = (72UL << 16) | 72UL;
    tags[1].ti_Tag = OT_PointHeight;
    tags[1].ti_Data = (ULONG)size << 16;
    tags[2].ti_Tag = TAG_END;
    if (ESetInfoA(&olf->olf_EEngine, tags) != OTERR_Success) {
        CloseOutlineFont(olf, NULL);
        return NULL;
    }
    return olf;
}
#endif

/* ------------------------------------------------------------------------ */
/* Measuring and drawing                                                     */
/* ------------------------------------------------------------------------ */


#if defined(__AMIGAOS4__)
/** The 1 bit glyph map of a character, to be released with EReleaseInfo */
static struct GlyphMap *rteUniGlyphMap(struct OutlineFont *olf, ULONG cp) {
    struct GlyphMap *gm = NULL;
    struct TagItem tags[2];
    tags[0].ti_Tag = cp > 0xffff ? OT_GlyphCode_32 : OT_GlyphCode;
    tags[0].ti_Data = cp;
    tags[1].ti_Tag = TAG_END;
    if (ESetInfoA(&olf->olf_EEngine, tags) != OTERR_Success)
        return NULL;
    tags[0].ti_Tag = OT_GlyphMap;
    tags[0].ti_Data = (ULONG)&gm;
    if (EObtainInfoA(&olf->olf_EEngine, tags) != OTERR_Success)
        return NULL;
    return gm;
}

static void rteUniReleaseGlyphMap(struct OutlineFont *olf,
                                  struct GlyphMap *gm) {
    struct TagItem tags[2];
    tags[0].ti_Tag = OT_GlyphMap;
    tags[0].ti_Data = (ULONG)gm;
    tags[1].ti_Tag = TAG_END;
    EReleaseInfoA(&olf->olf_EEngine, tags);
}

/** Advance in whole pixels: glm_Width is a fraction of the em */
static LONG rteUniGlyphAdvance(struct GlyphMap *gm, UWORD size) {
    return (LONG)(((LONG)gm->glm_Width * (LONG)size + 0x8000) >> 16);
}
#endif

/* ------------------------------------------------------------------------ */
/* Fallback list                                                             */
/* ------------------------------------------------------------------------ */

static const char *const *rteUniDefaults(UWORD set) {
    return set == RTE_UNI_SET_CJK ? rteUniFamiliesCJK : rteUniFamiliesOther;
}

/** ASCII case-insensitive equality, as font names are matched */
static BOOL rteUniSameName(CONST_STRPTR a, CONST_STRPTR b) {
    for (;; a++, b++) {
        UBYTE ca = *a, cb = *b;
        if (ca >= 'A' && ca <= 'Z')
            ca += 32;
        if (cb >= 'A' && cb <= 'Z')
            cb += 32;
        if (ca != cb)
            return FALSE;
        if (ca == '\0')
            return TRUE;
    }
}

/**
 * Size and checksum of how a font draws a character. FALSE when the engine
 * gives nothing for it at all.
 */
#if defined(__AMIGAOS4__)
static BOOL rteUniSignature(APTR font, ULONG cp, UWORD *w, UWORD *h,
                            ULONG *sum) {
    ULONG s = 0;
    struct GlyphMap *gm = rteUniGlyphMap((struct OutlineFont *)font, cp);
    ULONG y, x;
    *w = *h = 0;
    *sum = 0;
    if (gm == NULL)
        return FALSE;
    *w = gm->glm_BlackWidth;
    *h = gm->glm_BlackHeight;
    if (gm->glm_BitMap != NULL) {
        for (y = 0; y < gm->glm_BlackHeight; y++) {
            UBYTE *row = gm->glm_BitMap +
                         (gm->glm_BlackTop + y) * gm->glm_BMModulo;
            for (x = 0; x < gm->glm_BMModulo; x++)
                s = s * 31 + row[x];
        }
    }
    rteUniReleaseGlyphMap((struct OutlineFont *)font, gm);
    *sum = s;
    return TRUE;
}
#endif

/**
 * TRUE when the first len characters of name end in ".font" (any case).
 * name may go on after them, as the "/size" of "Name.font/16" does.
 */
static BOOL rteUniEndsFont(CONST_STRPTR name, ULONG len) {
    static const char suffix[] = ".font";
    ULONG i;
    if (len < 5)
        return FALSE;
    for (i = 0; i < 5; i++) {
        UBYTE c = name[len - 5 + i];
        if (c >= 'A' && c <= 'Z')
            c += 32;
        if (c != (UBYTE)suffix[i])
            return FALSE;
    }
    return TRUE;
}

/** Append a number to a string */
static void rteUniNumCat(char *buf, ULONG size, ULONG v) {
    char tmp[12];
    int i = 11;
    ULONG n = strlen(buf);
    tmp[i] = '\0';
    do {
        tmp[--i] = (char)('0' + v % 10);
        v /= 10;
    } while (v > 0 && i > 0);
    for (; tmp[i] != '\0' && n < size - 1; i++)
        buf[n++] = tmp[i];
    buf[n] = '\0';
}

/**
 * The .unicode file of an Amiga font: "Name.font" (or "Name", or with a
 * path) at a size becomes FONTS:Name/<size>.unicode
 */
static void rteUniBitmapPath(char *buf, ULONG size, CONST_STRPTR name,
                             ULONG nameLen, UWORD ysize) {
    ULONG n = 0, i;
    BOOL hasDir = FALSE;
    for (i = 0; i < nameLen; i++)
        if (name[i] == ':')
            hasDir = TRUE;
    if (rteUniEndsFont(name, nameLen))
        nameLen -= 5;
    buf[0] = '\0';
    if (!hasDir) {
        strcpy(buf, "FONTS:");
        n = 6;
    }
    for (i = 0; i < nameLen && n < size - 16; i++)
        buf[n++] = name[i];
    buf[n++] = '/';
    buf[n] = '\0';
    rteUniNumCat(buf, size, ysize);
    strncat(buf, ".unicode", size - strlen(buf) - 1);
}

/** A converted font's characters, at a size, if its .unicode file exists */
static struct RTEBitmapFont *rteUniOpenBitmapNamed(CONST_STRPTR name,
                                                   ULONG nameLen, UWORD px) {
    char path[160];
    if (nameLen == 0 || px == 0)
        return NULL;
    rteUniBitmapPath(path, sizeof(path), name, nameLen, px);
    return rteBitmapOpen((CONST_STRPTR)path);
}

/**
 * The preferences' Unicode font as "name/size": the length of the name and
 * the size. The size is what follows the last '/' when it is all digits,
 * so a name with a path ("Work:Fonts/Name.font/16") keeps its directory.
 */
static ULONG rteUniSpecName(CONST_STRPTR spec, UWORD *size) {
    ULONG len = strlen((const char *)spec), slash = len, i;
    UWORD s = 0;
    for (i = 0; i < len; i++)
        if (spec[i] == '/')
            slash = i;
    if (slash < len && slash + 1 < len) {
        for (i = slash + 1; i < len; i++) {
            if (spec[i] < '0' || spec[i] > '9')
                break;
            s = (UWORD)(s * 10 + (spec[i] - '0'));
        }
        if (i == len) {
            *size = s;
            return slash;
        }
    }
    *size = 0;
    return len;
}

/**
 * Open the font at a place of a set's list for a size:
 *   0      the text (or code) font's own .unicode file
 *   1      the Unicode font of the preferences: a converted bitmap font
 *          ("Name.font/size") or (OS4) an outline font
 *   2..    (OS4) outline fonts that are often installed
 *   then   every other converted font in FONTS:, at the text size first
 */
static struct RTEUniFont *rteUniChainFont(struct RTEData *data, UWORD set,
                                          UWORD which, UWORD i) {
    struct RTEUniFont *f = &data->uniFonts[set][which][i];
    const char *const *d = rteUniDefaults(set);
    CONST_STRPTR engineName = NULL;
    UWORD px = data->uniSize[which];
    UWORD n = 0;

    if (f->state != RTE_UF_UNTRIED)
        return f;
    f->state = RTE_UF_FAILED;
    if (px == 0)
        return f;
    while (d[n] != NULL)
        n++;

    if (i == 0) {
        struct TextFont *tf = which == 1 ? data->codeFont : data->font;
        CONST_STRPTR name =
            tf != NULL ? (CONST_STRPTR)tf->tf_Message.mn_Node.ln_Name : NULL;
        if (name != NULL)
            f->font = rteUniOpenBitmapNamed(name, strlen((const char *)name),
                                            tf->tf_YSize);
        if (f->font != NULL)
            f->kind = RTE_UFK_BITMAP;
    } else if (i == 1) {
        CONST_STRPTR spec = (CONST_STRPTR)data->cfgUniFont;
        UWORD specSize;
        ULONG len = rteUniSpecName(spec, &specSize);
        if (len > 0) {
            /* a converted font at the text size, else at its own size */
            f->font = rteUniOpenBitmapNamed(spec, len, px);
            if (f->font == NULL && specSize != 0 && specSize != px)
                f->font = rteUniOpenBitmapNamed(spec, len, specSize);
            if (f->font != NULL)
                f->kind = RTE_UFK_BITMAP;
            else
                engineName = spec;
        }
    } else if (i - 2 < n) {
        engineName = (CONST_STRPTR)d[i - 2];
        if (data->cfgUniFont[0] != '\0' &&
            rteUniSameName(engineName, (CONST_STRPTR)data->cfgUniFont))
            engineName = NULL; /* already tried as the chosen font */
    } else {
        /* the other converted fonts, leaving out the two tried above */
        struct TextFont *tf = which == 1 ? data->codeFont : data->font;
        CONST_STRPTR own =
            tf != NULL ? (CONST_STRPTR)tf->tf_Message.mn_Node.ln_Name : NULL;
        ULONG ownLen = own != NULL ? strlen((const char *)own) : 0;
        CONST_STRPTR chosen = (CONST_STRPTR)data->cfgUniFont;
        UWORD chosenSize;
        ULONG chosenLen = rteUniSpecName(chosen, &chosenSize);
        char path[RTE_CAT_PATH];
        if (rteUniEndsFont(own, ownLen))
            ownLen -= 5;
        if (rteUniEndsFont(chosen, chosenLen))
            chosenLen -= 5;
        if (rteUniAutoPath((UWORD)(i - 2 - n), px, own, ownLen, chosen,
                           chosenLen, path, sizeof(path))) {
            f->font = rteBitmapOpen((CONST_STRPTR)path);
            if (f->font != NULL)
                f->kind = RTE_UFK_BITMAP;
        }
    }

#if defined(__AMIGAOS4__)
    if (engineName != NULL && rteUniEngine()) {
        f->font = rteUniOpenOutline(engineName, px);
        if (f->font != NULL) {
            f->kind = RTE_UFK_ENGINE;
            /* U+FFFF is never mapped, so it shows the missing glyph */
            rteUniSignature(f->font, 0xffff, &f->ndW, &f->ndH, &f->ndSum);
        }
    }
#else
    (void)engineName;
#endif
    if (f->font != NULL)
        f->state = RTE_UF_OPEN;
    return f;
}

/** TRUE when a font of the list has the character */
static BOOL rteUniHas(struct RTEUniFont *f, ULONG cp) {
#if defined(__AMIGAOS4__)
    UWORD w, h;
    ULONG sum;
#endif
    if (f->kind == RTE_UFK_BITMAP)
        return rteBitmapGlyph((struct RTEBitmapFont *)f->font, cp) != NULL;
#if defined(__AMIGAOS4__)
    if (!rteUniSignature(f->font, cp, &w, &h, &sum))
        return FALSE;
    return !(w == f->ndW && h == f->ndH && sum == f->ndSum);
#else
    return FALSE;
#endif
}

/**
 * The first font of its set's list that has a slot's character, or NULL.
 * Decided once per size.
 */
static struct RTEUniFont *rteUniFontFor(struct RTEData *data,
                                        struct RTEUniGlyph *g, UWORD which) {
    UWORD i;

    if (g->font[which] == RTE_UNI_FONT_UNKNOWN) {
        g->font[which] = RTE_UNI_FONT_NONE;
        if (data->cfgUniEnabled && data->uniSize[which] != 0) {
            for (i = 0; i < RTE_UNI_CHAIN; i++) {
                struct RTEUniFont *f = rteUniChainFont(data, g->set, which, i);
                if (f->state == RTE_UF_OPEN && rteUniHas(f, g->cp[0])) {
                    g->font[which] = (UBYTE)i;
                    break;
                }
            }
        }
    }
    if (g->font[which] == RTE_UNI_FONT_NONE)
        return NULL;
    return &data->uniFonts[g->set][which][g->font[which]];
}

/** Which of the two fonts a style uses */
static UWORD rteUniWhich(UWORD style) {
    return (style & (RTE_S_CODE | RTE_S_CODEFONT)) ? 1 : 0;
}

/** Pixel advance of a slot, measured once per font */
static LONG rteUniAdvance(struct RTEData *data, UWORD slot, UWORD which) {
    struct RTEUniGlyph *g = &data->uni[slot];
    struct RTEUniFont *f;
    APTR font;
    LONG w = 0;

    if (g->adv[which] >= 0)
        return g->adv[which];
    f = rteUniFontFor(data, g, which);
    if (f == NULL)
        return -1;
    font = f->font;
    if (f->kind == RTE_UFK_BITMAP) {
        UWORD i;
        for (i = 0; i < g->n; i++) {
            const UBYTE *rec =
                rteBitmapGlyph((struct RTEBitmapFont *)font, g->cp[i]);
            if (rec != NULL)
                w += (WORD)rteGet16(rec + 8);
        }
        if (w <= 0)
            w = data->uniSize[which] / 2 + 1;
        g->adv[which] = (WORD)RTE_MIN(w, 0x7fff);
        return g->adv[which];
    }
#if defined(__AMIGAOS4__)
    {
        UWORD i;
        for (i = 0; i < g->n; i++) {
            struct GlyphMap *gm = rteUniGlyphMap(font, g->cp[i]);
            if (gm != NULL) {
                w += rteUniGlyphAdvance(gm, data->uniSize[which]);
                rteUniReleaseGlyphMap(font, gm);
            }
        }
    }
#endif
    if (w <= 0)
        w = data->uniSize[which] / 2 + 1;
    if (w > 0x7fff)
        w = 0x7fff;
    g->adv[which] = (WORD)w;
    return w;
}

/** Width of an RTE_G_UNI glyph: its advance, or the box when no font */
LONG rteUniWidth(struct RTEData *data, UWORD style, UWORD glyph) {
    UWORD slot = RTE_G_VALUE(glyph);
    LONG w;

    if (slot >= data->uniCount || !data->setup)
        return rteBoxWidth(data, style);
    w = rteUniAdvance(data, slot, rteUniWhich(style));
    if (w < 0)
        return rteBoxWidth(data, style);
    /* bold is smeared one pixel to the right, as graphics.library does */
    if (style & RTE_S_BOLD)
        w++;
    return w;
}

/**
 * Draw w x h pixels of 1 bit rows (starting at bit sx, sy of bits) with the
 * pen at dx, dy, clipped to the inclusive rectangle
 */
static void rteUniBlitRows(struct RastPort *rp, const UBYTE *bits,
                           ULONG modulo, LONG sx, LONG sy, LONG w, LONG h,
                           LONG dx, LONG dy, LONG clipL, LONG clipT,
                           LONG clipR, LONG clipB) {
    const UBYTE *src;
    if (bits == NULL || w <= 0 || h <= 0)
        return;
    if (dx < clipL) {
        sx += clipL - dx;
        w -= clipL - dx;
        dx = clipL;
    }
    if (dy < clipT) {
        sy += clipT - dy;
        h -= clipT - dy;
        dy = clipT;
    }
    if (dx + w - 1 > clipR)
        w = clipR - dx + 1;
    if (dy + h - 1 > clipB)
        h = clipB - dy + 1;
    if (w <= 0 || h <= 0)
        return;
    /* BltTemplate wants a word aligned start and a bit offset of 0..15 */
    src = bits + sy * modulo + (sx >> 4) * 2;
    BltTemplate((PLANEPTR)src, sx & 15, modulo, rp, dx, dy, w, h);
}

#if defined(__AMIGAOS4__)
/** Draw a 1 bit glyph map with its pen at (x, baseY), clipped */
static void rteUniBlitGlyph(struct RastPort *rp, struct GlyphMap *gm, LONG x,
                            LONG baseY, LONG clipL, LONG clipT, LONG clipR,
                            LONG clipB) {
    rteUniBlitRows(rp, gm->glm_BitMap, gm->glm_BMModulo, gm->glm_BlackLeft,
                   gm->glm_BlackTop, gm->glm_BlackWidth, gm->glm_BlackHeight,
                   x - gm->glm_X0 + gm->glm_BlackLeft,
                   baseY - gm->glm_Y0 + gm->glm_BlackTop, clipL, clipT, clipR,
                   clipB);
}
#endif

/** Draw a converted font's character with its pen at x on the baseline */
static LONG rteUniBlitBitmap(struct RastPort *rp, const UBYTE *rec, LONG x,
                             LONG baseY, LONG clipL, LONG clipT, LONG clipR,
                             LONG clipB) {
    /* Text() puts the font's baseline row on baseY, and the converter
     * counts the row just above the baseline as -1 */
    rteUniBlitRows(rp, rec + 12, rteGet16(rec + 10), 0, 0, rteGet16(rec + 4),
                   rteGet16(rec + 6), x + (WORD)rteGet16(rec),
                   baseY + 1 + (WORD)rteGet16(rec + 2), clipL, clipT, clipR,
                   clipB);
    return (WORD)rteGet16(rec + 8);
}

/**
 * Draw an RTE_G_UNI glyph with its pen at x on the baseline.
 * @return FALSE when there is no font, so the caller draws the box
 */
BOOL rteUniDraw(struct RTEData *data, struct RastPort *rp, UWORD style,
                UWORD glyph, LONG x, LONG baseY, LONG pen, LONG clipL,
                LONG clipT, LONG clipR, LONG clipB) {
    UWORD slot = RTE_G_VALUE(glyph);
    UWORD which = rteUniWhich(style);
    struct RTEUniGlyph *g;
    struct RTEUniFont *f;
    APTR font;
    LONG adv, pass, passes = (style & RTE_S_BOLD) ? 2 : 1;

    if (slot >= data->uniCount || !data->setup)
        return FALSE;
    g = &data->uni[slot];
    f = rteUniFontFor(data, g, which);
    if (f == NULL || (adv = rteUniAdvance(data, slot, which)) < 0)
        return FALSE;
    font = f->font;
    /* nothing of it shows: done */
    if (x > clipR || x + adv + passes <= clipL)
        return TRUE;

    if (f->kind == RTE_UFK_BITMAP) {
        SetAPen(rp, pen);
        SetDrMd(rp, JAM1);
        for (pass = 0; pass < passes; pass++) {
            LONG cx = x + pass;
            UWORD i;
            for (i = 0; i < g->n; i++) {
                const UBYTE *rec =
                    rteBitmapGlyph((struct RTEBitmapFont *)font, g->cp[i]);
                if (rec != NULL)
                    cx += rteUniBlitBitmap(rp, rec, cx, baseY, clipL, clipT,
                                           clipR, clipB);
            }
        }
        return TRUE;
    }

#if defined(__AMIGAOS4__)
    SetAPen(rp, pen);
    SetDrMd(rp, JAM1);
    for (pass = 0; pass < passes; pass++) {
        LONG cx = x + pass;
        UWORD i;
        for (i = 0; i < g->n; i++) {
            struct GlyphMap *gm = rteUniGlyphMap(font, g->cp[i]);
            if (gm == NULL)
                continue;
            rteUniBlitGlyph(rp, gm, cx, baseY, clipL, clipT, clipR, clipB);
            cx += rteUniGlyphAdvance(gm, data->uniSize[which]);
            rteUniReleaseGlyphMap(font, gm);
        }
    }
#else
    (void)font;
#endif
    return TRUE;
}

/* ------------------------------------------------------------------------ */
/* Line breaking                                                             */
/* ------------------------------------------------------------------------ */

/* Ideographic scripts break between any two characters */
static BOOL rteUniIsCJK(ULONG c) {
    return (c >= 0x1100 && c <= 0x11ff) ||   /* Hangul Jamo */
           (c >= 0x2e80 && c <= 0x9fff) ||   /* radicals, CJK symbols and
                                                punctuation, kana, Bopomofo,
                                                CJK ideographs */
           (c >= 0xa000 && c <= 0xa4cf) ||   /* Yi */
           (c >= 0xac00 && c <= 0xd7af) ||   /* Hangul syllables */
           (c >= 0xf900 && c <= 0xfaff) ||   /* compatibility ideographs */
           (c >= 0xfe30 && c <= 0xfe4f) ||   /* compatibility forms */
           (c >= 0xff00 && c <= 0xffef) ||   /* full and half width forms */
           (c >= 0x20000 && c <= 0x3fffd);   /* supplementary ideographs */
}

/* Kinsoku: characters that never start a line ... */
static const UWORD rteNoStart[] = {
    0x3001, 0x3002, 0xff0c, 0xff0e, 0x30fb, 0xff1a, 0xff1b, 0xff1f, 0xff01,
    0x309b, 0x309c, 0x30fd, 0x30fe, 0x309d, 0x309e, 0x3005, 0x30fc, 0x300d,
    0x300f, 0xff09, 0x3015, 0xff3d, 0xff5d, 0x3009, 0x300b, 0x3011, 0x3019,
    0x3017, 0x301f, 0x2019, 0x201d, 0x3041, 0x3043, 0x3045, 0x3047, 0x3049,
    0x3063, 0x3083, 0x3085, 0x3087, 0x308e, 0x30a1, 0x30a3, 0x30a5, 0x30a7,
    0x30a9, 0x30c3, 0x30e3, 0x30e5, 0x30e7, 0x30ee, 0x30f5, 0x30f6, 0x2026,
    0x2025, 0xff64, 0xff61, 0xff63, ')',    ']',    '}',    ',',    '.',
    '!',    '?',    ':',    ';',    0};

/* ... and characters that never end one */
static const UWORD rteNoEnd[] = {
    0x300c, 0x300e, 0xff08, 0x3014, 0xff3b, 0xff5b, 0x3008, 0x300a, 0x3010,
    0x3018, 0x3016, 0x301d, 0x2018, 0x201c, 0xff62, '(',    '[',    '{',
    0};

static BOOL rteUniInList(const UWORD *list, ULONG c) {
    if (c > 0xffff)
        return FALSE;
    while (*list != 0) {
        if (*list++ == c)
            return TRUE;
    }
    return FALSE;
}

/**
 * TRUE when a soft line break may go between two characters that have no
 * space between them: next to an ideograph, kana or hangul, unless kinsoku
 * forbids it
 */
BOOL rteUniBreakBetween(ULONG prev, ULONG cp) {
    if (prev == 0 || prev == ' ' || cp == ' ')
        return FALSE;
    if (!rteUniIsCJK(prev) && !rteUniIsCJK(cp))
        return FALSE;
    return !rteUniInList(rteNoStart, cp) && !rteUniInList(rteNoEnd, prev);
}
