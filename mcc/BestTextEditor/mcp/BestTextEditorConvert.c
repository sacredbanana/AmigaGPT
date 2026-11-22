/*
 * BestTextEditor.mcp - TrueType to Amiga bitmap font converter
 *
 * Renders a TrueType or OpenType font at one pixel size with stb_truetype
 * and writes it as
 *
 *   FONTS:<name>.font + FONTS:<name>/<size>   a standard Amiga bitmap font
 *       holding the system character set, so any program, the ASL font
 *       requester and BestTextEditor's text and code fonts can use it
 *
 *   FONTS:<name>/<size>.unicode   every other character of the font, in
 *       BestTextEditor's own format (see BestTextEditorUnicode.c), used for
 *       the characters the system character set lacks
 *
 * Glyphs are 1 bit, like every Amiga bitmap font, so they draw with the
 * blitter on any screen and need no font engine or FPU at run time.
 *
 * This runs inside a shared library, so it uses no C runtime that needs
 * startup code: memory comes from AllocVec and the few maths functions
 * stb_truetype wants are defined here.
 */
#include <diskfont/diskfont.h>
#include <dos/dos.h>
#include <stddef.h> /* size_t for stb_truetype; types only */
#include <exec/memory.h>
#include <exec/nodes.h>
#include <graphics/text.h>
#include <libraries/codesets.h>
#include <proto/codesets.h>
#include <proto/dos.h>
#include <proto/exec.h>
#include "BestTextEditorConvert.h"

#if defined(__AMIGAOS4__)
/* AmigaOS 4 names DeleteFile() Delete() */
#define DeleteFile(name) Delete(name)
#endif

/* ------------------------------------------------------------------------ */
/* stb_truetype without the C library                                       */
/* ------------------------------------------------------------------------ */

static double bteFloor(double x) {
    LONG i = (LONG)x;
    return (x < 0 && (double)i != x) ? (double)(i - 1) : (double)i;
}

static double bteCeil(double x) {
    LONG i = (LONG)x;
    return (x > 0 && (double)i != x) ? (double)(i + 1) : (double)i;
}

static double bteFabs(double x) { return x < 0 ? -x : x; }

static double bteSqrt(double x) {
    union {
        float f;
        ULONG u;
    } v;
    float r;
    if (x <= 0)
        return 0;
    /* a good first guess from the exponent, then Newton */
    v.f = (float)x;
    v.u = 0x1fbd1df5UL + (v.u >> 1);
    r = v.f;
    r = 0.5f * (r + (float)x / r);
    r = 0.5f * (r + (float)x / r);
    r = 0.5f * (r + (float)x / r);
    return r;
}

static double bteFmod(double x, double y) {
    return y == 0 ? 0 : x - y * bteFloor(x / y);
}

/* Only the signed distance field code, which is not used, wants these;
 * they are accurate enough for it all the same */
static double bteCbrt(double x) {
    double r = x > 1 ? x / 3 : 1;
    int i;
    if (x == 0)
        return 0;
    for (i = 0; i < 30; i++)
        r = r - (r * r * r - x) / (3 * r * r);
    return r;
}

static double btePow(double x, double y) {
    (void)y; /* stb_truetype only asks for cube roots */
    return bteCbrt(x);
}

static double bteCos(double x) {
    double t = 1, s = 1, x2;
    int i;
    while (x > 3.14159265358979)
        x -= 6.28318530717959;
    while (x < -3.14159265358979)
        x += 6.28318530717959;
    x2 = x * x;
    for (i = 1; i < 10; i++) {
        t = -t * x2 / ((2 * i - 1) * (2 * i));
        s += t;
    }
    return s;
}

static double bteAcos(double x) {
    BOOL neg = x < 0;
    double a = neg ? -x : x;
    double r = bteSqrt(1 - a) *
               (1.5707288 - 0.2121144 * a + 0.0742610 * a * a -
                0.0187293 * a * a * a);
    return neg ? 3.14159265358979 - r : r;
}

static ULONG bteStrlen(const char *s) {
    ULONG n = 0;
    while (s[n])
        n++;
    return n;
}

static void bteMemset(void *d, int c, ULONG n) {
    UBYTE *p = d;
    while (n--)
        *p++ = (UBYTE)c;
}

static void *bteAlloc(ULONG n) { return AllocVec(n > 0 ? n : 1, MEMF_ANY); }

static void bteFree(void *p) {
    if (p != NULL)
        FreeVec(p);
}

#define STBTT_STATIC
#define STB_TRUETYPE_IMPLEMENTATION
#define STBTT_ifloor(x) ((int)bteFloor(x))
#define STBTT_iceil(x) ((int)bteCeil(x))
#define STBTT_sqrt(x) bteSqrt(x)
#define STBTT_pow(x, y) btePow(x, y)
#define STBTT_fmod(x, y) bteFmod(x, y)
#define STBTT_cos(x) bteCos(x)
#define STBTT_acos(x) bteAcos(x)
#define STBTT_fabs(x) bteFabs(x)
#define STBTT_malloc(x, u) ((void)(u), bteAlloc(x))
#define STBTT_free(x, u) ((void)(u), bteFree(x))
#define STBTT_assert(x) ((void)0)
#define STBTT_strlen(x) bteStrlen(x)
#define STBTT_memcpy(d, s, n) CopyMem((APTR)(s), (APTR)(d), (n))
#define STBTT_memset(d, c, n) bteMemset((d), (c), (n))
/* stbtt_GetFontNameString calls memcpy directly */
#define memcpy(d, s, n) CopyMem((APTR)(s), (APTR)(d), (n))
#include "stb_truetype.h"
#undef memcpy

/* ------------------------------------------------------------------------ */
/* Helpers                                                                   */
/* ------------------------------------------------------------------------ */

static void put16(UBYTE *p, ULONG v) {
    p[0] = (UBYTE)(v >> 8);
    p[1] = (UBYTE)v;
}

static void put32(UBYTE *p, ULONG v) {
    p[0] = (UBYTE)(v >> 24);
    p[1] = (UBYTE)(v >> 16);
    p[2] = (UBYTE)(v >> 8);
    p[3] = (UBYTE)v;
}

static ULONG get16(const UBYTE *p) { return ((ULONG)p[0] << 8) | p[1]; }

static void bteStrCopy(char *d, CONST_STRPTR s, ULONG size) {
    ULONG i = 0;
    while (s[i] != '\0' && i < size - 1) {
        d[i] = s[i];
        i++;
    }
    d[i] = '\0';
}

static void bteStrCat(char *d, CONST_STRPTR s, ULONG size) {
    ULONG n = bteStrlen(d);
    bteStrCopy(d + n, s, size - n);
}

static void bteNumCat(char *d, ULONG v, ULONG size) {
    char tmp[12];
    int i = 11;
    tmp[i] = '\0';
    do {
        tmp[--i] = (char)('0' + v % 10);
        v /= 10;
    } while (v > 0 && i > 0);
    bteStrCat(d, tmp + i, size);
}

static BOOL bteWriteAll(BPTR fh, const void *buf, LONG len) {
    return Write(fh, (APTR)buf, len) == len;
}

/** The Unicode character for each byte of the system character set */
static void bteSystemCodeset(ULONG *map) {
    struct Library *CodesetsBase;
#if defined(__AMIGAOS4__)
    struct CodesetsIFace *ICodesets;
#endif
    struct codeset *cs;
    UWORD i;

    for (i = 0; i < 256; i++)
        map[i] = i; /* ISO-8859-1 without codesets.library */
    CodesetsBase = OpenLibrary(CODESETSNAME, CODESETSVER);
    if (CodesetsBase == NULL)
        return;
#if defined(__AMIGAOS4__)
    ICodesets =
        (struct CodesetsIFace *)GetInterface(CodesetsBase, "main", 1, NULL);
    if (ICodesets != NULL) {
#endif
        cs = CodesetsFindA(NULL, NULL);
        /* a UTF-8 system has no 8 bit set: Latin-1 is the useful half */
        if (cs != NULL && cs->MIBenum != 106) {
            for (i = 0; i < 256; i++) {
                UBYTE code = cs->table[i].code;
                if (code >= 0x80)
                    map[code] = cs->table[i].ucs4;
            }
        }
#if defined(__AMIGAOS4__)
        DropInterface((struct Interface *)ICodesets);
    }
#endif
    CloseLibrary(CodesetsBase);
}

/* ------------------------------------------------------------------------ */
/* Rendering                                                                 */
/* ------------------------------------------------------------------------ */

/* A pixel is set when the outline covers this much of it (0..255) */
#define BTE_THRESHOLD 100

struct BteGlyph {
    int x0, y0, w, h; /* box relative to the pen on the baseline */
    int advance;
};

struct BteRender {
    stbtt_fontinfo info;
    float scale;
    int ascent;     /* pixels above the baseline */
    UBYTE *scratch; /* 8 bit coverage of one glyph */
    ULONG scratchSize;
};

/**
 * Render a glyph into r->scratch (w x h bytes, one per pixel, 0 or 1).
 * @return FALSE when memory runs out
 */
static BOOL bteRenderGlyph(struct BteRender *r, int glyph, struct BteGlyph *g) {
    int adv, lsb, i, n;
    stbtt_GetGlyphHMetrics(&r->info, glyph, &adv, &lsb);
    g->advance = (int)bteFloor(adv * r->scale + 0.5);
    stbtt_GetGlyphBitmapBox(&r->info, glyph, r->scale, r->scale, &g->x0,
                            &g->y0, &g->w, &g->h);
    g->w -= g->x0; /* GetGlyphBitmapBox gives x1, y1 */
    g->h -= g->y0;
    if (g->w <= 0 || g->h <= 0) {
        g->w = g->h = 0;
        return TRUE;
    }
    n = g->w * g->h;
    if ((ULONG)n > r->scratchSize) {
        bteFree(r->scratch);
        r->scratchSize = (ULONG)n + 256;
        r->scratch = bteAlloc(r->scratchSize);
        if (r->scratch == NULL) {
            r->scratchSize = 0;
            return FALSE;
        }
    }
    stbtt_MakeGlyphBitmap(&r->info, r->scratch, g->w, g->h, g->w, r->scale,
                          r->scale, glyph);
    for (i = 0; i < n; i++)
        r->scratch[i] = r->scratch[i] >= BTE_THRESHOLD ? 1 : 0;
    return TRUE;
}

/* ------------------------------------------------------------------------ */
/* Amiga bitmap font                                                         */
/* ------------------------------------------------------------------------ */

#define BTE_LOCHAR 32
#define BTE_HICHAR 255
#define BTE_ENTRIES (BTE_HICHAR - BTE_LOCHAR + 2) /* + the default glyph */

/* Offsets in the font's code hunk: moveq #-1,d0 / rts, then the
 * DiskFontHeader (dfh_TF at 54) and the character data */
#define OFS_DFH 4
#define OFS_DFH_NAMEPTR (OFS_DFH + 10)
#define OFS_DFH_FILEID (OFS_DFH + 14)
#define OFS_DFH_NAME (OFS_DFH + 22)
#define OFS_TF (OFS_DFH + 54)
#define OFS_TF_TYPE (OFS_TF + 8)
#define OFS_TF_NAMEPTR (OFS_TF + 10)
#define OFS_TF_YSIZE (OFS_TF + 20)
#define OFS_TF_STYLE (OFS_TF + 22)
#define OFS_TF_FLAGS (OFS_TF + 23)
#define OFS_TF_XSIZE (OFS_TF + 24)
#define OFS_TF_BASELINE (OFS_TF + 26)
#define OFS_TF_BOLDSMEAR (OFS_TF + 28)
#define OFS_TF_LOCHAR (OFS_TF + 32)
#define OFS_TF_HICHAR (OFS_TF + 33)
#define OFS_TF_CHARDATA (OFS_TF + 34)
#define OFS_TF_MODULO (OFS_TF + 38)
#define OFS_TF_CHARLOC (OFS_TF + 40)
#define OFS_TF_CHARSPACE (OFS_TF + 44)
#define OFS_TF_CHARKERN (OFS_TF + 48)
#define OFS_DATA (OFS_TF + 52)

#define BTE_FONT_FLAGS (FPF_DISKFONT | FPF_PROPORTIONAL | FPF_DESIGNED)

static UBYTE *bteBuildFontWith(struct BteRender *r, CONST_STRPTR name,
                               UWORD ysize, const ULONG *codeset, ULONG *size,
                               struct BteGlyph *g, int *glyphs);

/**
 * Build the bitmap font's code hunk for the system character set.
 * @return AllocVec'd hunk of *size bytes (a multiple of 4), or NULL
 */
static UBYTE *bteBuildFont(struct BteRender *r, CONST_STRPTR name, UWORD ysize,
                           const ULONG *codeset, ULONG *size) {
    struct BteGlyph *g;
    int *glyphs;
    UBYTE *h = NULL;

    /* on the heap: a shared library runs on its caller's stack */
    g = AllocVec(BTE_ENTRIES * sizeof(struct BteGlyph), MEMF_ANY | MEMF_CLEAR);
    glyphs = AllocVec(BTE_ENTRIES * sizeof(int), MEMF_ANY | MEMF_CLEAR);
    if (g != NULL && glyphs != NULL)
        h = bteBuildFontWith(r, name, ysize, codeset, size, g, glyphs);
    bteFree(g);
    bteFree(glyphs);
    return h;
}

static UBYTE *bteBuildFontWith(struct BteRender *r, CONST_STRPTR name,
                               UWORD ysize, const ULONG *codeset, ULONG *size,
                               struct BteGlyph *g, int *glyphs) {
    ULONG bits = 0, modulo, dataSize, locOfs, spaceOfs, kernOfs, total, i;
    int baseRow = r->ascent; /* the row just below the baseline */
    int defW = ysize / 2 < 3 ? 3 : ysize / 2;
    UBYTE *h;
    ULONG bit;
    int xsize = 0;

    /* measure */
    for (i = 0; i < BTE_ENTRIES - 1; i++) {
        ULONG cp = codeset[BTE_LOCHAR + i];
        glyphs[i] = cp != 0 && cp != 0xfffd
                        ? stbtt_FindGlyphIndex(&r->info, (int)cp)
                        : 0;
        if (glyphs[i] == 0 && (BTE_LOCHAR + i) != ' ') {
            g[i].w = -1; /* drawn with the default glyph */
            continue;
        }
        if (!bteRenderGlyph(r, glyphs[i], &g[i]))
            return NULL;
        bits += g[i].w;
    }
    bits += defW;
    modulo = ((bits + 15) / 16) * 2;
    dataSize = modulo * ysize;
    if (bits > 0xffff)
        return NULL; /* CharLoc offsets are 16 bit */
    locOfs = OFS_DATA + dataSize;
    spaceOfs = locOfs + BTE_ENTRIES * 4;
    kernOfs = spaceOfs + BTE_ENTRIES * 2;
    total = (kernOfs + BTE_ENTRIES * 2 + 3) & ~3UL;
    h = AllocVec(total, MEMF_ANY | MEMF_CLEAR);
    if (h == NULL)
        return NULL;

    /* header */
    put32(h, 0x70ff4e75UL); /* moveq #-1,d0 ; rts */
    h[OFS_DFH + 8] = NT_FONT;
    put32(h + OFS_DFH_NAMEPTR, OFS_DFH_NAME);
    put16(h + OFS_DFH_FILEID, DFH_ID);
    bteStrCopy((char *)h + OFS_DFH_NAME, name, MAXFONTNAME);
    h[OFS_TF_TYPE] = NT_FONT;
    put32(h + OFS_TF_NAMEPTR, OFS_DFH_NAME);
    put16(h + OFS_TF_YSIZE, ysize);
    h[OFS_TF_STYLE] = FS_NORMAL;
    h[OFS_TF_FLAGS] = BTE_FONT_FLAGS;
    put16(h + OFS_TF_BASELINE, baseRow > 0 ? baseRow - 1 : 0);
    put16(h + OFS_TF_BOLDSMEAR, 1);
    h[OFS_TF_LOCHAR] = BTE_LOCHAR;
    h[OFS_TF_HICHAR] = BTE_HICHAR;
    put32(h + OFS_TF_CHARDATA, OFS_DATA);
    put16(h + OFS_TF_MODULO, modulo);
    put32(h + OFS_TF_CHARLOC, locOfs);
    put32(h + OFS_TF_CHARSPACE, spaceOfs);
    put32(h + OFS_TF_CHARKERN, kernOfs);

    /* the default glyph, a box, goes last in the strip */
    {
        ULONG dbit = bits - defW, e = BTE_ENTRIES - 1;
        int top = baseRow - (ysize * 6) / 10, bottom = baseRow - 1, x, y;
        if (top < 0)
            top = 0;
        for (y = top; y <= bottom; y++) {
            for (x = 0; x < defW; x++) {
                if (y == top || y == bottom || x == 0 || x == defW - 1) {
                    ULONG b = dbit + x;
                    h[OFS_DATA + y * modulo + (b >> 3)] |= 0x80 >> (b & 7);
                }
            }
        }
        put32(h + locOfs + e * 4, (dbit << 16) | (ULONG)defW);
        put16(h + spaceOfs + e * 2, defW + 1);
        put16(h + kernOfs + e * 2, 1);
    }

    /* the characters */
    bit = 0;
    for (i = 0; i < BTE_ENTRIES - 1; i++) {
        int x, y;
        if (g[i].w < 0) {
            /* missing: the same entry as the default glyph */
            ULONG e = BTE_ENTRIES - 1;
            CopyMem(h + locOfs + e * 4, h + locOfs + i * 4, 4);
            CopyMem(h + spaceOfs + e * 2, h + spaceOfs + i * 2, 2);
            CopyMem(h + kernOfs + e * 2, h + kernOfs + i * 2, 2);
            continue;
        }
        if (g[i].w > 0 && !bteRenderGlyph(r, glyphs[i], &g[i])) {
            FreeVec(h);
            return NULL;
        }
        for (y = 0; y < g[i].h; y++) {
            int row = baseRow + g[i].y0 + y;
            if (row < 0 || row >= ysize)
                continue; /* taller than the font: clipped */
            for (x = 0; x < g[i].w; x++) {
                if (r->scratch[y * g[i].w + x]) {
                    ULONG b = bit + x;
                    h[OFS_DATA + row * modulo + (b >> 3)] |= 0x80 >> (b & 7);
                }
            }
        }
        put32(h + locOfs + i * 4, (bit << 16) | (ULONG)g[i].w);
        put16(h + spaceOfs + i * 2, (ULONG)(WORD)(g[i].advance - g[i].x0));
        put16(h + kernOfs + i * 2, (ULONG)(WORD)g[i].x0);
        bit += g[i].w;
        if (BTE_LOCHAR + i == 'n')
            xsize = g[i].advance;
    }
    put16(h + OFS_TF_XSIZE, xsize > 0 ? xsize : ysize / 2);
    *size = total;
    return h;
}

/** Write a code hunk as a loadable file with its six pointer relocations */
static BOOL bteWriteHunkFile(CONST_STRPTR path, const UBYTE *hunk, ULONG size) {
    static const ULONG relocs[] = {OFS_DFH_NAMEPTR, OFS_TF_NAMEPTR,
                                   OFS_TF_CHARDATA, OFS_TF_CHARLOC,
                                   OFS_TF_CHARSPACE, OFS_TF_CHARKERN};
    UBYTE head[24], tail[4 * 10];
    ULONG longs = size / 4, i;
    BPTR fh;
    BOOL ok;

    put32(head, 0x3f3);     /* HUNK_HEADER */
    put32(head + 4, 0);     /* no resident libraries */
    put32(head + 8, 1);     /* one hunk */
    put32(head + 12, 0);    /* first */
    put32(head + 16, 0);    /* last */
    put32(head + 20, longs);
    fh = Open((STRPTR)path, MODE_NEWFILE);
    if (fh == 0)
        return FALSE;
    ok = bteWriteAll(fh, head, 24);
    put32(tail, 0x3e9); /* HUNK_CODE */
    put32(tail + 4, longs);
    ok = ok && bteWriteAll(fh, tail, 8) && bteWriteAll(fh, hunk, size);
    put32(tail, 0x3ec); /* HUNK_RELOC32 */
    put32(tail + 4, 6);
    put32(tail + 8, 0); /* in hunk 0 */
    for (i = 0; i < 6; i++)
        put32(tail + 12 + i * 4, relocs[i]);
    put32(tail + 36, 0);
    ok = ok && bteWriteAll(fh, tail, 40);
    put32(tail, 0x3f2); /* HUNK_END */
    ok = ok && bteWriteAll(fh, tail, 4);
    Close(fh);
    if (!ok)
        DeleteFile((STRPTR)path);
    return ok;
}

/**
 * Add the size to FONTS:<name>.font, keeping the sizes already there.
 * @return FALSE when it cannot be written, or a .font of another kind
 * (an outline font) has the name
 */
static BOOL bteWriteContents(CONST_STRPTR name, UWORD ysize) {
    char path[300], entryName[MAXFONTPATH];
    UBYTE *old = NULL, *buf;
    ULONG oldEntries = 0, n, i;
    UWORD id = FCH_ID;
    LONG len = 0;
    BPTR fh;
    BOOL ok;

    bteStrCopy(path, "FONTS:", sizeof(path));
    bteStrCat(path, name, sizeof(path));
    bteStrCat(path, ".font", sizeof(path));
    bteStrCopy(entryName, name, sizeof(entryName));
    bteStrCat(entryName, "/", sizeof(entryName));
    bteNumCat(entryName, ysize, sizeof(entryName));

    if ((fh = Open((STRPTR)path, MODE_OLDFILE)) != 0) {
        UBYTE hdr[4];
        if (Read(fh, hdr, 4) == 4) {
            id = (UWORD)get16(hdr);
            oldEntries = get16(hdr + 2);
            if (id != FCH_ID && id != TFCH_ID) {
                Close(fh);
                return FALSE; /* an outline or unknown font: leave it */
            }
            len = oldEntries * sizeof(struct FontContents);
            if (len > 0 && (old = AllocVec(len, MEMF_ANY)) != NULL &&
                Read(fh, old, len) != len) {
                FreeVec(old);
                old = NULL;
            }
            if (old == NULL)
                oldEntries = 0;
        }
        Close(fh);
    }

    buf = AllocVec(4 + (oldEntries + 1) * sizeof(struct FontContents),
                   MEMF_ANY | MEMF_CLEAR);
    if (buf == NULL) {
        bteFree(old);
        return FALSE;
    }
    n = 0;
    for (i = 0; i < oldEntries; i++) {
        UBYTE *e = old + i * sizeof(struct FontContents);
        /* the size being written replaces its old entry */
        if (get16(e + MAXFONTPATH) == ysize)
            continue;
        CopyMem(e, buf + 4 + n * sizeof(struct FontContents),
                sizeof(struct FontContents));
        n++;
    }
    {
        UBYTE *e = buf + 4 + n * sizeof(struct FontContents);
        bteStrCopy((char *)e, entryName,
                   id == TFCH_ID ? MAXFONTPATH - 2 : MAXFONTPATH);
        put16(e + MAXFONTPATH, ysize);
        e[MAXFONTPATH + 2] = FS_NORMAL;
        e[MAXFONTPATH + 3] = BTE_FONT_FLAGS;
        n++;
    }
    put16(buf, id);
    put16(buf + 2, n);
    bteFree(old);

    ok = FALSE;
    if ((fh = Open((STRPTR)path, MODE_NEWFILE)) != 0) {
        ok = bteWriteAll(fh, buf, 4 + n * sizeof(struct FontContents));
        Close(fh);
    }
    FreeVec(buf);
    return ok;
}

/** Size of an open file, or -1; the file position is left at the start */
static LONG bteFileSize(BPTR fh) {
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

/** Move to an absolute position; FALSE on failure */
static BOOL bteSeekTo(BPTR fh, LONG pos) {
#if defined(__AMIGAOS4__)
    return ChangeFilePosition(fh, pos, OFFSET_BEGINNING) != 0;
#else
    return Seek(fh, pos, OFFSET_BEGINNING) >= 0;
#endif
}

/* ------------------------------------------------------------------------ */
/* Unicode glyphs                                                            */
/* ------------------------------------------------------------------------ */

/* The characters looked for: all of Unicode's planes 0 to 2 above ASCII */
#define BTE_UNI_FIRST 0x80
#define BTE_UNI_LAST 0x2ffff

/**
 * Write FONTS:<name>/<size>.unicode: header, sorted index of (code point,
 * offset), then one record per character (see BestTextEditorUnicode.c).
 */
static LONG bteWriteUnicode(struct BteRender *r, struct BteConvert *c,
                            UWORD size, CONST_STRPTR path) {
    ULONG count = 0, cp, done = 0, i;
    ULONG *cps;
    UBYTE *index;
    BPTR fh;
    LONG rc = BTEC_OK;
    ULONG offset;
    UBYTE hdr[16];

    /* which characters the font has */
    for (cp = BTE_UNI_FIRST; cp <= BTE_UNI_LAST; cp++) {
        if (stbtt_FindGlyphIndex(&r->info, (int)cp) != 0)
            count++;
    }
    cps = AllocVec((count + 1) * sizeof(ULONG), MEMF_ANY);
    index = AllocVec((count + 1) * 8, MEMF_ANY | MEMF_CLEAR);
    if (cps == NULL || index == NULL) {
        bteFree(cps);
        bteFree(index);
        return BTEC_MEMORY;
    }
    i = 0;
    for (cp = BTE_UNI_FIRST; cp <= BTE_UNI_LAST && i < count; cp++) {
        if (stbtt_FindGlyphIndex(&r->info, (int)cp) != 0)
            cps[i++] = cp;
    }

    fh = Open((STRPTR)path, MODE_NEWFILE);
    if (fh == 0) {
        FreeVec(cps);
        FreeVec(index);
        return BTEC_WRITE;
    }
    hdr[0] = 'B';
    hdr[1] = 'T';
    hdr[2] = 'E';
    hdr[3] = 'U';
    put16(hdr + 4, 1); /* version */
    put16(hdr + 6, size);
    put16(hdr + 8, (ULONG)r->ascent);
    put16(hdr + 10, 0);
    put32(hdr + 12, count);
    /* the index is written again once the offsets are known */
    if (!bteWriteAll(fh, hdr, 16) || !bteWriteAll(fh, index, count * 8))
        rc = BTEC_WRITE;
    offset = 16 + count * 8;

    for (i = 0; i < count && rc == BTEC_OK; i++) {
        struct BteGlyph g;
        UBYTE rec[12], *rows = NULL;
        ULONG modulo, x, y;
        int glyph = stbtt_FindGlyphIndex(&r->info, (int)cps[i]);
        if (!bteRenderGlyph(r, glyph, &g)) {
            rc = BTEC_MEMORY;
            break;
        }
        modulo = g.w > 0 ? ((g.w + 15) / 16) * 2 : 0;
        put16(rec, (ULONG)(WORD)g.x0);
        put16(rec + 2, (ULONG)(WORD)g.y0);
        put16(rec + 4, g.w);
        put16(rec + 6, g.h);
        put16(rec + 8, (ULONG)(WORD)g.advance);
        put16(rec + 10, modulo);
        if (modulo > 0) {
            rows = AllocVec(modulo * g.h, MEMF_ANY | MEMF_CLEAR);
            if (rows == NULL) {
                rc = BTEC_MEMORY;
                break;
            }
            for (y = 0; y < (ULONG)g.h; y++)
                for (x = 0; x < (ULONG)g.w; x++)
                    if (r->scratch[y * g.w + x])
                        rows[y * modulo + (x >> 3)] |= 0x80 >> (x & 7);
        }
        if (!bteWriteAll(fh, rec, 12) ||
            (rows != NULL && !bteWriteAll(fh, rows, modulo * g.h)))
            rc = BTEC_WRITE;
        bteFree(rows);
        put32(index + i * 8, cps[i]);
        put32(index + i * 8 + 4, offset);
        offset += 12 + modulo * g.h;
        done++;
        if ((done & 63) == 0 && c->progress != NULL &&
            !c->progress(c->user, c, done, count))
            rc = BTEC_STOPPED;
    }
    if (rc == BTEC_OK) {
        if (!bteSeekTo(fh, 16) ||
            !bteWriteAll(fh, index, count * 8))
            rc = BTEC_WRITE;
    }
    Close(fh);
    if (rc != BTEC_OK)
        DeleteFile((STRPTR)path);
    c->glyphs = BTE_HICHAR - BTE_LOCHAR + 1 + count;
    FreeVec(cps);
    FreeVec(index);
    return rc;
}

/* ------------------------------------------------------------------------ */
/* Entry point                                                               */
/* ------------------------------------------------------------------------ */

/** Read a whole file into an AllocVec'd buffer */
static UBYTE *bteReadFile(CONST_STRPTR path, ULONG *size) {
    BPTR fh = Open((STRPTR)path, MODE_OLDFILE);
    UBYTE *buf = NULL;
    LONG len;

    if (fh == 0)
        return NULL;
    if ((len = bteFileSize(fh)) > 12 &&
        (buf = AllocVec(len, MEMF_ANY)) != NULL) {
        if (Read(fh, buf, len) != len) {
            FreeVec(buf);
            buf = NULL;
        } else {
            *size = (ULONG)len;
        }
    }
    Close(fh);
    return buf;
}

struct BteWork {
    struct BteRender r;
    ULONG codeset[256];
    char dir[300];
    char path[320];
};

/** Make one size of the font: the Amiga font and, if asked, .unicode */
static LONG bteConvertSize(struct BteWork *w, struct BteConvert *c,
                           UWORD size) {
    ULONG hunkSize = 0;
    UBYTE *hunk;
    int asc, desc, gap;
    BPTR lock;
    LONG rc;

    /* the pixel size is the distance between baselines, as for any Amiga
     * font, so the whole height fits */
    w->r.scale = stbtt_ScaleForPixelHeight(&w->r.info, (float)size);
    stbtt_GetFontVMetrics(&w->r.info, &asc, &desc, &gap);
    w->r.ascent = (int)bteFloor(asc * w->r.scale + 0.5);
    if (w->r.ascent < 1)
        w->r.ascent = 1;
    if (w->r.ascent > size)
        w->r.ascent = size;

    hunk = bteBuildFont(&w->r, c->name, size, w->codeset, &hunkSize);
    if (hunk == NULL)
        return BTEC_MEMORY;
    bteStrCopy(w->dir, "FONTS:", sizeof(w->dir));
    bteStrCat(w->dir, c->name, sizeof(w->dir));
    if ((lock = CreateDir((STRPTR)w->dir)) != 0)
        UnLock(lock);
    bteStrCopy(w->path, w->dir, sizeof(w->path));
    bteStrCat(w->path, "/", sizeof(w->path));
    bteNumCat(w->path, size, sizeof(w->path));
    rc = BTEC_WRITE;
    if (bteWriteHunkFile(w->path, hunk, hunkSize) &&
        bteWriteContents(c->name, size)) {
        rc = BTEC_OK;
        c->glyphs = BTE_HICHAR - BTE_LOCHAR + 1;
    }
    FreeVec(hunk);
    if (rc == BTEC_OK && c->everything) {
        bteStrCat(w->path, ".unicode", sizeof(w->path));
        rc = bteWriteUnicode(&w->r, c, size, w->path);
    }
    return rc;
}

LONG bteConvertFont(struct BteConvert *c) {
    struct BteWork *w;
    ULONG fileSize = 0;
    UBYTE *file;
    LONG rc = BTEC_OK;
    UWORD i;

    c->glyphs = 0;
    c->current = 0;
    if (c->numSizes == 0 || c->numSizes > BTEC_MAX_SIZES || c->name == NULL ||
        c->name[0] == '\0')
        return BTEC_FONT;
    for (i = 0; i < c->numSizes; i++)
        if (c->sizes[i] < 4 || c->sizes[i] > 128)
            return BTEC_FONT;
    w = AllocVec(sizeof(struct BteWork), MEMF_ANY | MEMF_CLEAR);
    if (w == NULL)
        return BTEC_MEMORY;
    /* read once, for every size */
    file = bteReadFile(c->file, &fileSize);
    if (file == NULL) {
        FreeVec(w);
        return BTEC_READ;
    }
    if (!stbtt_InitFont(&w->r.info, file,
                        stbtt_GetFontOffsetForIndex(file, 0))) {
        FreeVec(file);
        FreeVec(w);
        return BTEC_FONT;
    }
    bteSystemCodeset(w->codeset);
    for (i = 0; i < c->numSizes && rc == BTEC_OK; i++) {
        c->current = i;
        if (c->progress != NULL && !c->progress(c->user, c, 0, 0)) {
            rc = BTEC_STOPPED;
            break;
        }
        rc = bteConvertSize(w, c, c->sizes[i]);
    }
    bteFree(w->r.scratch);
    FreeVec(file);
    FreeVec(w);
    return rc;
}
