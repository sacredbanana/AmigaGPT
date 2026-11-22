/*
 * BestTextEditor.mcp - the BestTextEditor page of MUI preferences
 *
 * Fonts, editor backgrounds and text colours, accent colours and the eight
 * chat bubble styles. Values are kept in the application's MUI configuration
 * under the MUICFG_BestTextEditor_* IDs from BestTextEditorConfig.h, and only
 * when they differ from the defaults, so a missing item always means
 * "default" on the .mcc side.
 */
#include <clib/alib_protos.h>
#include <exec/memory.h>
#include <libraries/asl.h>
#include <libraries/mui.h>
#include <proto/exec.h>
#include <proto/intuition.h>
#include <proto/muimaster.h>
#include <proto/utility.h>
#include <string.h>
#include <SDI_compiler.h>
#include <SDI_hook.h>
#include <mui/BestTextEditor_mcc.h>
#if !defined(__AMIGAOS4__)
#include <libraries/ttengine.h>
#include <proto/ttengine.h>
#endif
#include "BestTextEditorConfig.h"
#include "BestTextEditorConvert.h"
#include "BestTextEditor_mcp_cat.h"
#include "private.h"

#define FONT_SPEC_LENGTH 64

/* Localised labels, filled once by prefsInitStrings() after the catalog is
 * open. They are shared by every prefs object and never change. */
static CONST_STRPTR pageTitles[3];
static CONST_STRPTR bubbleTitles[BESTTEXTEDITOR_MAX_BUBBLE_STYLES + 1];
static CONST_STRPTR sideNames[5];
static CONST_STRPTR penLabels[BTE_CFG_PEN_COUNT];
static CONST_STRPTR convCharsNames[3];

void prefsInitStrings(void) {
    static const char *const numbers[] = {"1", "2", "3", "4",
                                          "5", "6", "7", "8"};
    UWORD i;

    pageTitles[0] = MCP_PAGE_TEXT;
    pageTitles[1] = MCP_PAGE_BUBBLES;
    pageTitles[2] = NULL;
    for (i = 0; i < BESTTEXTEDITOR_MAX_BUBBLE_STYLES; i++)
        bubbleTitles[i] = (CONST_STRPTR)numbers[i];
    bubbleTitles[BESTTEXTEDITOR_MAX_BUBBLE_STYLES] = NULL;
    /* in MUIV_BestTextEditor_Bubble_* order, starting at Left (1) */
    sideNames[0] = MCP_ALIGN_LEFT;
    sideNames[1] = MCP_ALIGN_RIGHT;
    sideNames[2] = MCP_ALIGN_CENTER;
    sideNames[3] = MCP_ALIGN_FULL;
    sideNames[4] = NULL;
    penLabels[0] = MCP_PEN_LINKS;
    penLabels[1] = MCP_PEN_CODE_BACKGROUND;
    penLabels[2] = MCP_PEN_CODE_TEXT;
    penLabels[3] = MCP_PEN_QUOTES;
    penLabels[4] = MCP_PEN_RULES;
    penLabels[5] = MCP_PEN_CURSOR;
    penLabels[6] = MCP_PEN_SELECTION;
    penLabels[7] = MCP_PEN_SELECTED_TEXT;
    convCharsNames[0] = MCP_CONVERT_CHARS_ALL;
    convCharsNames[1] = MCP_CONVERT_CHARS_SYSTEM;
    convCharsNames[2] = NULL;
}

/* ------------------------------------------------------------------------ */
/* Gadgets                                                                   */
/* ------------------------------------------------------------------------ */

static Object *makeFontPopup(Object **string, CONST_STRPTR title,
                             BOOL fixedOnly) {
    // clang-format off
    return PopaslObject,
        MUIA_Popstring_String, *string = StringObject,
            StringFrame,
            MUIA_String_MaxLen, FONT_SPEC_LENGTH,
            MUIA_CycleChain, TRUE,
            MUIA_ShortHelp, MCP_FONT_HELP,
        End,
        MUIA_Popstring_Button, PopButton(MUII_PopUp),
        MUIA_Popasl_Type, ASL_FontRequest,
        ASLFO_TitleText, title,
        ASLFO_FixedWidthOnly, fixedOnly,
    End;
    // clang-format on
}

/**
 * The Unicode font gadget. On AmigaOS 3 and MorphOS the fonts are
 * ttengine.library families, offered in a Poplist; on AmigaOS 4 they are
 * outline fonts, picked with the ASL font requester.
 */
static Object *makeUnicodeFontPopup(Object **string, STRPTR *families) {
#if defined(__AMIGAOS4__)
    (void)families;
    // clang-format off
    return PopaslObject,
        MUIA_Popstring_String, *string = StringObject,
            StringFrame,
            MUIA_String_MaxLen, FONT_SPEC_LENGTH,
            MUIA_CycleChain, TRUE,
            MUIA_ShortHelp, MCP_UNICODE_FONT_HELP,
        End,
        MUIA_Popstring_Button, PopButton(MUII_PopUp),
        MUIA_Popasl_Type, ASL_FontRequest,
        ASLFO_TitleText, MCP_UNICODE_FONT,
    End;
    // clang-format on
#else
    Object *str;
    // clang-format off
    str = StringObject,
        StringFrame,
        MUIA_String_MaxLen, FONT_SPEC_LENGTH,
        MUIA_CycleChain, TRUE,
        MUIA_ShortHelp, MCP_UNICODE_FONT_HELP,
    End;
    // clang-format on
    *string = str;
    if (str == NULL || families == NULL || families[0] == NULL)
        return str;
    // clang-format off
    return PoplistObject,
        MUIA_Popstring_String, str,
        MUIA_Popstring_Button, PopButton(MUII_PopUp),
        MUIA_Poplist_Array, families,
    End;
    // clang-format on
#endif
}

/**
 * Says why TrueType fonts cannot be used when ttengine.library is missing
 * (AmigaOS 3), and an empty space otherwise
 */
static Object *makeTTEngineNotice(void) {
#if !defined(__AMIGAOS4__)
    if (TTEngineBase == NULL) {
        // clang-format off
        return TextObject,
            MUIA_Text_Contents, MCP_TTENGINE_MISSING,
            MUIA_Text_SetMin, FALSE,
        End;
        // clang-format on
    }
#endif
    return HSpace(0);
}

static Object *makePen(CONST_STRPTR title) {
    // clang-format off
    return PoppenObject,
        MUIA_Window_Title, title,
        MUIA_CycleChain, TRUE,
        MUIA_ShortHelp, title,
    End;
    // clang-format on
}

static Object *makeTextPen(void) {
    // clang-format off
    return PoppenObject,
        MUIA_Window_Title, MCP_TEXT_PEN,
        MUIA_CycleChain, TRUE,
        MUIA_ShortHelp, MCP_TEXT_PEN_HELP,
    End;
    // clang-format on
}

static Object *makeBackground(void) {
    // clang-format off
    return MUI_NewObject(MUIC_Popimage,
        MUIA_Imageadjust_Type, MUIV_Imageadjust_Type_Background,
        MUIA_Window_Title, MCP_BACKGROUND,
        MUIA_CycleChain, TRUE,
        MUIA_ShortHelp, MCP_BACKGROUND,
        TAG_DONE);
    // clang-format on
}

static Object *makeColumnTitle(CONST_STRPTR title) {
    // clang-format off
    return TextObject,
        MUIA_Text_Contents, title,
        MUIA_Text_PreParse, "\33c",
    End;
    // clang-format on
}

static Object *makeBubblePage(struct BubbleGadgets *g) {
    // clang-format off
    return ColGroup(2),
        Child, Label1(MCP_ALIGNMENT),
        Child, g->side = CycleObject,
            MUIA_Cycle_Entries, sideNames,
            MUIA_CycleChain, TRUE,
        End,
        Child, Label1(MCP_MAX_WIDTH),
        Child, g->width = SliderObject,
            MUIA_Numeric_Min, BTE_MIN_BUBBLE_WIDTH,
            MUIA_Numeric_Max, 100,
            MUIA_Numeric_Format, "%ld %%",
            MUIA_CycleChain, TRUE,
        End,
        Child, Label1(MCP_BACKGROUND),
        Child, g->background = makePen(MCP_BACKGROUND),
        Child, Label1(MCP_AUTO_TEXT),
        Child, HGroup,
            Child, g->autoText = CheckMark(TRUE),
            Child, HSpace(0),
        End,
        Child, Label1(MCP_TEXT_COLOR),
        Child, g->text = makePen(MCP_TEXT_COLOR),
    End;
    // clang-format on
}

/* ------------------------------------------------------------------------ */
/* Configuration <-> gadgets                                                 */
/* ------------------------------------------------------------------------ */

static void setPen(Object *pen, CONST_STRPTR spec) {
    struct MUI_PenSpec ps;
    memset(&ps, 0, sizeof(ps));
    strncpy(ps.buf, (const char *)spec, sizeof(ps.buf) - 1);
    set(pen, MUIA_Pendisplay_Spec, &ps);
}

/* The pen spec a bubble's colour gadget shows by default */
static void defaultBubbleSpec(ULONG rgb, char *buf) {
    if (rgb == MUIV_BestTextEditor_Color_Auto)
        rgb = 0x000000;
    bteRGBToSpec(rgb, buf);
}

static ULONG findULong(Object *config, ULONG id, ULONG def) {
    ULONG *v = (ULONG *)DoMethod(config, MUIM_Dataspace_Find, id);
    return v != NULL ? *v : def;
}

static CONST_STRPTR findString(Object *config, ULONG id, CONST_STRPTR def) {
    CONST_STRPTR s = (CONST_STRPTR)DoMethod(config, MUIM_Dataspace_Find, id);
    return s != NULL ? s : def;
}

static IPTR mConfigToGadgets(struct IClass *cl, Object *obj,
                             struct MUIP_Mccprefs_ConfigToGadgets *msg) {
    struct PrefsData *data = INST_DATA(cl, obj);
    Object *config = msg->configdata;
    char def[32];
    UWORD i;

    set(data->textFont, MUIA_String_Contents,
        findString(config, MUICFG_BestTextEditor_TextFont, ""));
    set(data->codeFont, MUIA_String_Contents,
        findString(config, MUICFG_BestTextEditor_CodeFont, ""));
    set(data->uniFont, MUIA_String_Contents,
        findString(config, MUICFG_BestTextEditor_UnicodeFont, ""));
    set(data->uniEnable, MUIA_Selected,
        findULong(config, MUICFG_BestTextEditor_Unicode,
                  BTE_DEFAULT_UNICODE) != 0);
    set(data->editBack, MUIA_Imagedisplay_Spec,
        findString(config, MUICFG_BestTextEditor_EditBack,
                   (CONST_STRPTR)BTE_DEFAULT_EDIT_BACK));
    set(data->readBack, MUIA_Imagedisplay_Spec,
        findString(config, MUICFG_BestTextEditor_ReadBack,
                   (CONST_STRPTR)BTE_DEFAULT_READ_BACK));
    setPen(data->editText,
           findString(config, MUICFG_BestTextEditor_EditTextPen,
                      (CONST_STRPTR)BTE_DEFAULT_TEXT_PEN));
    setPen(data->readText,
           findString(config, MUICFG_BestTextEditor_ReadTextPen,
                      (CONST_STRPTR)BTE_DEFAULT_TEXT_PEN));
    set(data->autoColors, MUIA_Selected,
        findULong(config, MUICFG_BestTextEditor_AutoColors,
                  BTE_DEFAULT_AUTOCOLORS) != 0);
    for (i = 0; i < BTE_CFG_PEN_COUNT; i++)
        setPen(data->pens[i],
               findString(config, MUICFG_BestTextEditor_LinkPen + i,
                          (CONST_STRPTR)bteDefaultPens[i]));

    for (i = 0; i < BESTTEXTEDITOR_MAX_BUBBLE_STYLES; i++) {
        const struct BteBubbleDefault *d = &bteDefaultBubbles[i];
        struct BubbleGadgets *g = &data->bubble[i];
        ULONG base = BTE_CFG_BUBBLE(i);
        ULONG side = findULong(config, base + BTE_CFG_BUBBLE_SIDE, d->side);

        if (side < MUIV_BestTextEditor_Bubble_Left ||
            side > MUIV_BestTextEditor_Bubble_Full)
            side = d->side;
        set(g->side, MUIA_Cycle_Active, side - MUIV_BestTextEditor_Bubble_Left);
        set(g->width, MUIA_Numeric_Value,
            findULong(config, base + BTE_CFG_BUBBLE_WIDTH, d->maxWidth));
        bteRGBToSpec(d->background, def);
        setPen(g->background,
               findString(config, base + BTE_CFG_BUBBLE_BACKGROUND,
                          (CONST_STRPTR)def));
        set(g->autoText, MUIA_Selected,
            findULong(config, base + BTE_CFG_BUBBLE_AUTOTEXT,
                      d->text == MUIV_BestTextEditor_Color_Auto) != 0);
        defaultBubbleSpec(d->text, def);
        setPen(g->text, findString(config, base + BTE_CFG_BUBBLE_TEXT,
                                   (CONST_STRPTR)def));
    }
    return 0;
}

/* Store a value, or remove it when it is the default */
static void storeULong(Object *config, ULONG id, ULONG value, ULONG def) {
    if (value == def)
        DoMethod(config, MUIM_Dataspace_Remove, id);
    else
        DoMethod(config, MUIM_Dataspace_Add, (IPTR)&value, sizeof(value), id);
}

static void storeString(Object *config, ULONG id, CONST_STRPTR value) {
    if (value == NULL || value[0] == '\0')
        DoMethod(config, MUIM_Dataspace_Remove, id);
    else
        DoMethod(config, MUIM_Dataspace_Add, (IPTR)value,
                 strlen((const char *)value) + 1, id);
}

static void storePen(Object *config, ULONG id, Object *pen,
                     CONST_STRPTR def) {
    struct MUI_PenSpec *spec = NULL;
    get(pen, MUIA_Pendisplay_Spec, &spec);
    if (spec == NULL || strcmp(spec->buf, (const char *)def) == 0)
        DoMethod(config, MUIM_Dataspace_Remove, id);
    else
        DoMethod(config, MUIM_Dataspace_Add, (IPTR)spec, sizeof(*spec), id);
}

static void storeImage(Object *config, ULONG id, Object *image,
                       CONST_STRPTR def) {
    STRPTR spec = NULL;
    get(image, MUIA_Imagedisplay_Spec, &spec);
    if (spec == NULL || spec[0] == '\0' ||
        strcmp((const char *)spec, (const char *)def) == 0 ||
        strlen((const char *)spec) >= BTE_IMAGE_SPEC_LENGTH)
        DoMethod(config, MUIM_Dataspace_Remove, id);
    else
        storeString(config, id, spec);
}

static ULONG getULong(Object *o, ULONG attr) {
    IPTR v = 0;
    get(o, attr, &v);
    return (ULONG)v;
}

static IPTR mGadgetsToConfig(struct IClass *cl, Object *obj,
                             struct MUIP_Mccprefs_GadgetsToConfig *msg) {
    struct PrefsData *data = INST_DATA(cl, obj);
    Object *config = msg->configdata;
    STRPTR s = NULL;
    char def[32];
    UWORD i;

    get(data->textFont, MUIA_String_Contents, &s);
    storeString(config, MUICFG_BestTextEditor_TextFont, s);
    s = NULL;
    get(data->codeFont, MUIA_String_Contents, &s);
    storeString(config, MUICFG_BestTextEditor_CodeFont, s);
    s = NULL;
    get(data->uniFont, MUIA_String_Contents, &s);
    storeString(config, MUICFG_BestTextEditor_UnicodeFont, s);
    storeULong(config, MUICFG_BestTextEditor_Unicode,
               getULong(data->uniEnable, MUIA_Selected) != 0,
               BTE_DEFAULT_UNICODE);
    storeImage(config, MUICFG_BestTextEditor_EditBack, data->editBack,
               (CONST_STRPTR)BTE_DEFAULT_EDIT_BACK);
    storeImage(config, MUICFG_BestTextEditor_ReadBack, data->readBack,
               (CONST_STRPTR)BTE_DEFAULT_READ_BACK);
    storePen(config, MUICFG_BestTextEditor_EditTextPen, data->editText,
             (CONST_STRPTR)BTE_DEFAULT_TEXT_PEN);
    storePen(config, MUICFG_BestTextEditor_ReadTextPen, data->readText,
             (CONST_STRPTR)BTE_DEFAULT_TEXT_PEN);
    storeULong(config, MUICFG_BestTextEditor_AutoColors,
               getULong(data->autoColors, MUIA_Selected) != 0,
               BTE_DEFAULT_AUTOCOLORS);
    for (i = 0; i < BTE_CFG_PEN_COUNT; i++)
        storePen(config, MUICFG_BestTextEditor_LinkPen + i, data->pens[i],
                 (CONST_STRPTR)bteDefaultPens[i]);

    for (i = 0; i < BESTTEXTEDITOR_MAX_BUBBLE_STYLES; i++) {
        const struct BteBubbleDefault *d = &bteDefaultBubbles[i];
        struct BubbleGadgets *g = &data->bubble[i];
        ULONG base = BTE_CFG_BUBBLE(i);

        storeULong(config, base + BTE_CFG_BUBBLE_SIDE,
                   getULong(g->side, MUIA_Cycle_Active) +
                       MUIV_BestTextEditor_Bubble_Left,
                   d->side);
        storeULong(config, base + BTE_CFG_BUBBLE_WIDTH,
                   getULong(g->width, MUIA_Numeric_Value), d->maxWidth);
        bteRGBToSpec(d->background, def);
        storePen(config, base + BTE_CFG_BUBBLE_BACKGROUND, g->background,
                 (CONST_STRPTR)def);
        storeULong(config, base + BTE_CFG_BUBBLE_AUTOTEXT,
                   getULong(g->autoText, MUIA_Selected) != 0,
                   d->text == MUIV_BestTextEditor_Color_Auto);
        defaultBubbleSpec(d->text, def);
        storePen(config, base + BTE_CFG_BUBBLE_TEXT, g->text,
                 (CONST_STRPTR)def);
    }
    return 0;
}


/* ------------------------------------------------------------------------ */
/* TrueType converter                                                        */
/* ------------------------------------------------------------------------ */

#define CONV_STATUS_LENGTH 160

#ifndef MAKE_ID
#define MAKE_ID(a, b, c, d)                                                    \
    ((ULONG)(a) << 24 | (ULONG)(b) << 16 | (ULONG)(c) << 8 | (ULONG)(d))
#endif

/* Copy a localised template into buf, putting s for %s and n for %ld */
static void convFormat(char *buf, ULONG size, CONST_STRPTR tmpl,
                       CONST_STRPTR s, LONG n1, LONG n2) {
    ULONG o = 0;
    LONG nums[2];
    UWORD ni = 0;
    nums[0] = n1;
    nums[1] = n2;
    while (*tmpl != '\0' && o < size - 1) {
        if (tmpl[0] == '%' && tmpl[1] == 's' && s != NULL) {
            CONST_STRPTR q = s;
            while (*q != '\0' && o < size - 1)
                buf[o++] = *q++;
            tmpl += 2;
        } else if (tmpl[0] == '%' && tmpl[1] == 'l' && tmpl[2] == 'd' &&
                   ni < 2) {
            char num[12];
            int i = 11;
            ULONG v = nums[ni] < 0 ? (ULONG)-nums[ni] : (ULONG)nums[ni];
            num[i] = '\0';
            do {
                num[--i] = (char)('0' + v % 10);
                v /= 10;
            } while (v > 0 && i > 1);
            if (nums[ni++] < 0)
                num[--i] = '-';
            for (; num[i] != '\0' && o < size - 1; i++)
                buf[o++] = num[i];
            tmpl += 3;
        } else {
            buf[o++] = *tmpl++;
        }
    }
    buf[o] = '\0';
}

static void convSetStatus(struct PrefsData *data, CONST_STRPTR text) {
    set(data->convStatus, MUIA_Text_Contents, text);
}

/** The font name a file suggests: its base name without the extension */
static void convNameFromFile(CONST_STRPTR file, char *name, ULONG size) {
    CONST_STRPTR base = file, q;
    ULONG n = 0;
    for (q = file; *q != '\0'; q++)
        if (*q == '/' || *q == ':')
            base = q + 1;
    while (base[n] != '\0' && base[n] != '.' && n < size - 1) {
        UBYTE c = base[n];
        /* spaces and anything odd become dashes, so FONTS: paths stay
         * simple and dfh_Name (32 bytes) holds it */
        name[n] = (c > ' ' && c != '/' && c != ':' && c != '"') ? c : '-';
        n++;
    }
    name[n] = '\0';
}

static IPTR mFileChanged(struct IClass *cl, Object *obj, Msg msg) {
    struct PrefsData *data = INST_DATA(cl, obj);
    STRPTR file = NULL, name = NULL;
    char suggestion[32];
    get(data->convFile, MUIA_String_Contents, &file);
    get(data->convName, MUIA_String_Contents, &name);
    /* follow the file while the name is empty or still the suggestion,
     * so typing a path does not leave its first letter as the name */
    if (file != NULL &&
        (name == NULL || name[0] == '\0' ||
         strcmp((const char *)name, data->convSuggested) == 0)) {
        convNameFromFile(file, suggestion, sizeof(suggestion));
        strcpy(data->convSuggested, suggestion);
        set(data->convName, MUIA_String_Contents, suggestion);
    }
    (void)msg;
    return 0;
}

static Object *makeConverterWindow(struct PrefsData *d) {
    // clang-format off
    return WindowObject,
        MUIA_Window_Title, MCP_CONVERT_TITLE,
        MUIA_Window_ID, MAKE_ID('B', 'T', 'E', 'C'),
        WindowContents, VGroup,
            Child, ColGroup(2),
                Child, Label2(MCP_CONVERT_FILE),
                Child, PopaslObject,
                    MUIA_Popstring_String, d->convFile = StringObject,
                        StringFrame,
                        MUIA_String_MaxLen, 256,
                        MUIA_CycleChain, TRUE,
                    End,
                    MUIA_Popstring_Button, PopButton(MUII_PopFile),
                    ASLFR_TitleText, MCP_CONVERT_FILE,
                    ASLFR_DoPatterns, TRUE,
                    ASLFR_InitialPattern, "#?.(ttf|otf|ttc)",
                End,
                Child, Label2(MCP_CONVERT_NAME),
                Child, d->convName = StringObject,
                    StringFrame,
                    MUIA_String_MaxLen, 30,
                    MUIA_String_Reject, ":/\" ",
                    MUIA_CycleChain, TRUE,
                    MUIA_ShortHelp, MCP_CONVERT_NAME_HELP,
                End,
                Child, Label1(MCP_CONVERT_SIZE),
                Child, d->convSize = SliderObject,
                    MUIA_Numeric_Min, 6,
                    MUIA_Numeric_Max, 64,
                    MUIA_Numeric_Value, 13,
                    MUIA_CycleChain, TRUE,
                End,
                Child, Label1(MCP_CONVERT_CHARS),
                Child, d->convChars = CycleObject,
                    MUIA_Cycle_Entries, convCharsNames,
                    MUIA_CycleChain, TRUE,
                End,
                Child, Label1(MCP_CONVERT_USE),
                Child, HGroup,
                    Child, d->convUseText = CheckMark(FALSE),
                    Child, LLabel1(MCP_TEXT_FONT),
                    Child, d->convUseCode = CheckMark(FALSE),
                    Child, LLabel1(MCP_CODE_FONT),
                    Child, d->convUseUni = CheckMark(TRUE),
                    Child, LLabel1(MCP_UNICODE_FONT),
                    Child, HSpace(0),
                End,
            End,
            Child, d->convGauge = GaugeObject,
                GaugeFrame,
                MUIA_Gauge_Horiz, TRUE,
                MUIA_Gauge_Max, 100,
                MUIA_FixHeightTxt, "X",
            End,
            Child, d->convStatus = TextObject,
                MUIA_Text_Contents, MCP_CONVERT_READY,
                MUIA_Text_SetMin, FALSE,
            End,
            Child, HGroup,
                Child, d->convStart = SimpleButton(MCP_CONVERT_START),
                Child, HSpace(0),
                Child, d->convClose = SimpleButton(MCP_CONVERT_CLOSE),
            End,
        End,
    End;
    // clang-format on
}

static IPTR mOpenConverter(struct IClass *cl, Object *obj, Msg msg) {
    struct PrefsData *data = INST_DATA(cl, obj);
    Object *app = _app(obj);
    (void)msg;
    if (data->convWin == NULL) {
        if (app == NULL)
            return 0;
        data->convWin = makeConverterWindow(data);
        if (data->convWin == NULL)
            return 0;
        data->convApp = app;
        set(data->convUseText, MUIA_CycleChain, TRUE);
        set(data->convUseCode, MUIA_CycleChain, TRUE);
        set(data->convUseUni, MUIA_CycleChain, TRUE);
        set(data->convStart, MUIA_CycleChain, TRUE);
        set(data->convClose, MUIA_CycleChain, TRUE);
        DoMethod(app, OM_ADDMEMBER, (IPTR)data->convWin);
        DoMethod(data->convWin, MUIM_Notify, MUIA_Window_CloseRequest, TRUE,
                 (IPTR)obj, 1, MUIM_BTEP_CloseConverter);
        DoMethod(data->convClose, MUIM_Notify, MUIA_Pressed, FALSE, (IPTR)obj,
                 1, MUIM_BTEP_CloseConverter);
        DoMethod(data->convStart, MUIM_Notify, MUIA_Pressed, FALSE, (IPTR)obj,
                 1, MUIM_BTEP_Convert);
        DoMethod(data->convFile, MUIM_Notify, MUIA_String_Contents,
                 MUIV_EveryTime, (IPTR)obj, 1, MUIM_BTEP_FileChanged);
        /* start with the size of the font these preferences show */
        if (_font(obj) != NULL)
            set(data->convSize, MUIA_Numeric_Value, _font(obj)->tf_YSize);
    }
    set(data->convWin, MUIA_Window_Open, TRUE);
    return 0;
}

static IPTR mCloseConverter(struct IClass *cl, Object *obj, Msg msg) {
    struct PrefsData *data = INST_DATA(cl, obj);
    (void)msg;
    if (data->convBusy)
        data->convStop = TRUE; /* the conversion ends at its next check */
    else if (data->convWin != NULL)
        set(data->convWin, MUIA_Window_Open, FALSE);
    return 0;
}

/* Called by the converter every 64 characters: show the progress and let
 * MUI handle input, which is how Stop gets pressed */
static BOOL convProgress(APTR user, ULONG done, ULONG total) {
    struct PrefsData *data = user;
    char status[CONV_STATUS_LENGTH];
    set(data->convGauge, MUIA_Gauge_Current,
        total > 0 ? (done * 100) / total : 0);
    convFormat(status, sizeof(status), MCP_CONVERT_WORKING, NULL, (LONG)done,
               (LONG)total);
    convSetStatus(data, status);
    DoMethod(data->convApp, MUIM_Application_InputBuffered);
    return !data->convStop;
}

static IPTR mConvert(struct IClass *cl, Object *obj, Msg msg) {
    struct PrefsData *data = INST_DATA(cl, obj);
    struct BteConvert c;
    STRPTR file = NULL, name = NULL;
    char spec[48], status[CONV_STATUS_LENGTH], saved[48];
    BOOL useText, useCode, useUni;
    LONG rc;
    (void)msg;

    if (data->convBusy)
        return 0;
    if (!prefsMathReady()) {
        convSetStatus(data, MCP_CONVERT_ERR_MEMORY);
        return 0;
    }
    get(data->convFile, MUIA_String_Contents, &file);
    get(data->convName, MUIA_String_Contents, &name);
    if (file == NULL || file[0] == '\0') {
        convSetStatus(data, MCP_CONVERT_READY);
        return 0;
    }
    if (name == NULL || name[0] == '\0') {
        convSetStatus(data, MCP_CONVERT_ERR_NAME);
        return 0;
    }
    useText = getULong(data->convUseText, MUIA_Selected) != 0;
    useCode = getULong(data->convUseCode, MUIA_Selected) != 0;
    useUni = getULong(data->convUseUni, MUIA_Selected) != 0;

    memset(&c, 0, sizeof(c));
    c.file = file;
    c.name = name;
    c.size = (UWORD)getULong(data->convSize, MUIA_Numeric_Value);
    /* the Unicode font is the part outside the character set */
    c.everything = getULong(data->convChars, MUIA_Cycle_Active) == 0 || useUni;
    c.progress = convProgress;
    c.user = data;

    data->convBusy = TRUE;
    data->convStop = FALSE;
    set(data->convStart, MUIA_Disabled, TRUE);
    set(data->convClose, MUIA_Text_Contents, MCP_CONVERT_STOP);
    set(data->convGauge, MUIA_Gauge_Current, 0);
    convSetStatus(data, MCP_CONVERT_WORKING_SET);
    set(data->convApp, MUIA_Application_Sleep, FALSE);
    DoMethod(data->convApp, MUIM_Application_InputBuffered);

    rc = bteConvertFont(&c);

    data->convBusy = FALSE;
    set(data->convStart, MUIA_Disabled, FALSE);
    set(data->convClose, MUIA_Text_Contents, MCP_CONVERT_CLOSE);
    set(data->convGauge, MUIA_Gauge_Current, rc == BTEC_OK ? 100 : 0);

    /* "Name.font/13" is the spec the font gadgets and the class read */
    spec[0] = '\0';
    convFormat(spec, sizeof(spec), "%s.font/%ld", name, c.size, 0);
    switch (rc) {
    case BTEC_OK:
        convFormat(saved, sizeof(saved), "FONTS:%s.font", name, 0, 0);
        convFormat(status, sizeof(status), MCP_CONVERT_DONE, saved,
                   (LONG)c.glyphs, 0);
        if (useText)
            set(data->textFont, MUIA_String_Contents, spec);
        if (useCode)
            set(data->codeFont, MUIA_String_Contents, spec);
        if (useUni) {
            set(data->uniFont, MUIA_String_Contents, spec);
            set(data->uniEnable, MUIA_Selected, TRUE);
        }
        break;
    case BTEC_STOPPED:
        convFormat(status, sizeof(status), MCP_CONVERT_STOPPED, NULL, 0, 0);
        break;
    case BTEC_READ:
        convFormat(status, sizeof(status), MCP_CONVERT_ERR_READ, NULL, 0, 0);
        break;
    case BTEC_FONT:
        convFormat(status, sizeof(status), MCP_CONVERT_ERR_FONT, NULL, 0, 0);
        break;
    case BTEC_WRITE:
        convFormat(status, sizeof(status), MCP_CONVERT_ERR_WRITE, NULL, 0, 0);
        break;
    default:
        convFormat(status, sizeof(status), MCP_CONVERT_ERR_MEMORY, NULL, 0, 0);
        break;
    }
    convSetStatus(data, status);
    return 0;
}

/* ------------------------------------------------------------------------ */
/* Object                                                                    */
/* ------------------------------------------------------------------------ */

/* MUI 4 and later add a context menu (defaults, last saved, presets) and
 * real time preview to registered gadgets. MUI 3.8 has no such method. */
static void registerGadget(Object *obj, Object *gadget, ULONG id,
                           CONST_STRPTR title, ULONG attr) {
    if (MUIMasterBase->lib_Version < 20)
        return;
    DoMethod(obj, MUIM_Mccprefs_RegisterGadget, (IPTR)gadget, id, 2,
             (IPTR)title, attr);
}

static IPTR mNew(struct IClass *cl, Object *obj, struct opSet *msg) {
    struct PrefsData tmp;
    struct PrefsData *data;
    struct TagItem tags[3];
    struct opSet superMsg;
    Object *bubblePages[BESTTEXTEDITOR_MAX_BUBBLE_STYLES];
    Object *page, *notice, *convertButton = NULL;
    UWORD i;

    memset(&tmp, 0, sizeof(tmp));
    for (i = 0; i < BESTTEXTEDITOR_MAX_BUBBLE_STYLES; i++)
        bubblePages[i] = makeBubblePage(&tmp.bubble[i]);
#if !defined(__AMIGAOS4__)
    if (TTEngineBase != NULL) {
        struct TagItem none = {TAG_END, 0};
        tmp.uniFamilies = TT_ObtainFamilyListA(&none);
    }
#endif

    // clang-format off
    page = RegisterGroup(pageTitles),
        MUIA_CycleChain, TRUE,

        Child, VGroup,
            Child, ColGroup(2), GroupFrameT(MCP_GROUP_FONTS),
                Child, Label2(MCP_TEXT_FONT),
                Child, makeFontPopup(&tmp.textFont, MCP_TEXT_FONT, FALSE),
                Child, Label2(MCP_CODE_FONT),
                Child, makeFontPopup(&tmp.codeFont, MCP_CODE_FONT, TRUE),
                Child, Label2(MCP_UNICODE_FONT),
                Child, makeUnicodeFontPopup(&tmp.uniFont, tmp.uniFamilies),
                Child, HSpace(0),
                Child, HGroup,
                    Child, tmp.uniEnable = CheckMark(BTE_DEFAULT_UNICODE),
                    Child, LLabel1(MCP_UNICODE_ENABLE),
                    Child, HSpace(0),
                End,
                Child, HSpace(0),
                Child, notice = makeTTEngineNotice(),
                Child, HSpace(0),
                Child, HGroup,
                    Child, convertButton = SimpleButton(MCP_CONVERT_BUTTON),
                    Child, HSpace(0),
                End,
            End,
            Child, ColGroup(3), GroupFrameT(MCP_GROUP_EDITOR),
                Child, HSpace(0),
                Child, makeColumnTitle(MCP_BACKGROUND),
                Child, makeColumnTitle(MCP_TEXT_PEN),
                Child, Label1(MCP_EDITABLE),
                Child, tmp.editBack = makeBackground(),
                Child, tmp.editText = makeTextPen(),
                Child, Label1(MCP_READ_ONLY),
                Child, tmp.readBack = makeBackground(),
                Child, tmp.readText = makeTextPen(),
            End,
            Child, VGroup, GroupFrameT(MCP_GROUP_COLORS),
                Child, HGroup,
                    Child, tmp.autoColors = CheckMark(BTE_DEFAULT_AUTOCOLORS),
                    Child, LLabel1(MCP_AUTO_COLORS),
                    Child, HSpace(0),
                End,
                Child, tmp.penGroup = ColGroup(4),
                    Child, Label1(penLabels[0]), Child, tmp.pens[0] = makePen(penLabels[0]),
                    Child, Label1(penLabels[1]), Child, tmp.pens[1] = makePen(penLabels[1]),
                    Child, Label1(penLabels[2]), Child, tmp.pens[2] = makePen(penLabels[2]),
                    Child, Label1(penLabels[3]), Child, tmp.pens[3] = makePen(penLabels[3]),
                    Child, Label1(penLabels[4]), Child, tmp.pens[4] = makePen(penLabels[4]),
                    Child, Label1(penLabels[5]), Child, tmp.pens[5] = makePen(penLabels[5]),
                    Child, Label1(penLabels[6]), Child, tmp.pens[6] = makePen(penLabels[6]),
                    Child, Label1(penLabels[7]), Child, tmp.pens[7] = makePen(penLabels[7]),
                End,
            End,
            Child, VSpace(0),
        End,

        Child, VGroup,
            Child, TextObject,
                MUIA_Text_Contents, MCP_BUBBLES_INFO,
                MUIA_Text_SetMin, FALSE,
            End,
            Child, RegisterGroup(bubbleTitles),
                MUIA_CycleChain, TRUE,
                Child, bubblePages[0],
                Child, bubblePages[1],
                Child, bubblePages[2],
                Child, bubblePages[3],
                Child, bubblePages[4],
                Child, bubblePages[5],
                Child, bubblePages[6],
                Child, bubblePages[7],
            End,
            Child, VSpace(0),
        End,
    End;
    // clang-format on

    if (page == NULL) {
#if !defined(__AMIGAOS4__)
        if (tmp.uniFamilies != NULL)
            TT_FreeFamilyList(tmp.uniFamilies);
#endif
        return 0;
    }

    tags[0].ti_Tag = Child;
    tags[0].ti_Data = (IPTR)page;
    tags[1].ti_Tag = TAG_MORE;
    tags[1].ti_Data = (IPTR)msg->ops_AttrList;
    superMsg.MethodID = OM_NEW;
    superMsg.ops_AttrList = tags;
    superMsg.ops_GInfo = msg->ops_GInfo;
    obj = (Object *)DoSuperMethodA(cl, obj, (Msg)&superMsg);
    if (obj == NULL) {
        MUI_DisposeObject(page);
#if !defined(__AMIGAOS4__)
        if (tmp.uniFamilies != NULL)
            TT_FreeFamilyList(tmp.uniFamilies);
#endif
        return 0;
    }
    data = INST_DATA(cl, obj);
    *data = tmp;

    /* Hand picked colours only matter while Automatic colours is off */
    DoMethod(data->autoColors, MUIM_Notify, MUIA_Selected, MUIV_EveryTime,
             (IPTR)data->penGroup, 3, MUIM_Set, MUIA_Disabled,
             MUIV_TriggerValue);
    set(data->penGroup, MUIA_Disabled, BTE_DEFAULT_AUTOCOLORS);

    registerGadget(obj, data->textFont, MUICFG_BestTextEditor_TextFont,
                   MCP_TEXT_FONT, MUIA_String_Contents);
    registerGadget(obj, data->codeFont, MUICFG_BestTextEditor_CodeFont,
                   MCP_CODE_FONT, MUIA_String_Contents);

    /* The font only matters while the fallback is on */
    DoMethod(data->uniEnable, MUIM_Notify, MUIA_Selected, MUIV_EveryTime,
             (IPTR)data->uniFont, 3, MUIM_Set, MUIA_Disabled,
             MUIV_NotTriggerValue);
    registerGadget(obj, data->uniFont, MUICFG_BestTextEditor_UnicodeFont,
                   MCP_UNICODE_FONT, MUIA_String_Contents);
    registerGadget(obj, data->uniEnable, MUICFG_BestTextEditor_Unicode,
                   MCP_UNICODE_ENABLE, MUIA_Selected);
    set(convertButton, MUIA_ShortHelp, MCP_CONVERT_BUTTON_HELP);
    /* reachable with Tab like the other gadgets */
    set(convertButton, MUIA_CycleChain, TRUE);
    set(data->uniEnable, MUIA_CycleChain, TRUE);
    DoMethod(convertButton, MUIM_Notify, MUIA_Pressed, FALSE, (IPTR)obj, 1,
             MUIM_BTEP_OpenConverter);
    (void)notice;
    registerGadget(obj, data->editBack, MUICFG_BestTextEditor_EditBack,
                   MCP_EDITABLE, MUIA_Imagedisplay_Spec);
    registerGadget(obj, data->editText, MUICFG_BestTextEditor_EditTextPen,
                   MCP_EDITABLE, MUIA_Pendisplay_Spec);
    registerGadget(obj, data->readBack, MUICFG_BestTextEditor_ReadBack,
                   MCP_READ_ONLY, MUIA_Imagedisplay_Spec);
    registerGadget(obj, data->readText, MUICFG_BestTextEditor_ReadTextPen,
                   MCP_READ_ONLY, MUIA_Pendisplay_Spec);
    registerGadget(obj, data->autoColors, MUICFG_BestTextEditor_AutoColors,
                   MCP_AUTO_COLORS, MUIA_Selected);
    for (i = 0; i < BTE_CFG_PEN_COUNT; i++)
        registerGadget(obj, data->pens[i], MUICFG_BestTextEditor_LinkPen + i,
                       penLabels[i], MUIA_Pendisplay_Spec);

    for (i = 0; i < BESTTEXTEDITOR_MAX_BUBBLE_STYLES; i++) {
        struct BubbleGadgets *g = &data->bubble[i];
        ULONG base = BTE_CFG_BUBBLE(i);
        BOOL autoText = bteDefaultBubbles[i].text == MUIV_BestTextEditor_Color_Auto;

        DoMethod(g->autoText, MUIM_Notify, MUIA_Selected, MUIV_EveryTime,
                 (IPTR)g->text, 3, MUIM_Set, MUIA_Disabled, MUIV_TriggerValue);
        set(g->autoText, MUIA_Selected, autoText);
        set(g->text, MUIA_Disabled, autoText);

        registerGadget(obj, g->side, base + BTE_CFG_BUBBLE_SIDE, MCP_ALIGNMENT,
                       MUIA_Cycle_Active);
        registerGadget(obj, g->width, base + BTE_CFG_BUBBLE_WIDTH,
                       MCP_MAX_WIDTH, MUIA_Numeric_Value);
        registerGadget(obj, g->background, base + BTE_CFG_BUBBLE_BACKGROUND,
                       MCP_BACKGROUND, MUIA_Pendisplay_Spec);
        registerGadget(obj, g->autoText, base + BTE_CFG_BUBBLE_AUTOTEXT,
                       MCP_AUTO_TEXT, MUIA_Selected);
        registerGadget(obj, g->text, base + BTE_CFG_BUBBLE_TEXT,
                       MCP_TEXT_COLOR, MUIA_Pendisplay_Spec);
    }
    return (IPTR)obj;
}

static IPTR mDispose(struct IClass *cl, Object *obj, Msg msg) {
    struct PrefsData *data = INST_DATA(cl, obj);
    STRPTR *families = data->uniFamilies;
    if (data->convWin != NULL) {
        set(data->convWin, MUIA_Window_Open, FALSE);
        DoMethod(data->convApp, OM_REMMEMBER, (IPTR)data->convWin);
        MUI_DisposeObject(data->convWin);
        data->convWin = NULL;
    }
    /* the Poplist shows the list until it is gone */
    IPTR rc = DoSuperMethodA(cl, obj, msg);
#if !defined(__AMIGAOS4__)
    if (families != NULL)
        TT_FreeFamilyList(families);
#else
    (void)families;
#endif
    return rc;
}

DISPATCHER(_DispatcherP) {
    switch (msg->MethodID) {
    case OM_NEW:
        return mNew(cl, obj, (struct opSet *)msg);
    case OM_DISPOSE:
        return mDispose(cl, obj, msg);
    case MUIM_BTEP_OpenConverter:
        return mOpenConverter(cl, obj, msg);
    case MUIM_BTEP_CloseConverter:
        return mCloseConverter(cl, obj, msg);
    case MUIM_BTEP_Convert:
        return mConvert(cl, obj, msg);
    case MUIM_BTEP_FileChanged:
        return mFileChanged(cl, obj, msg);
    case MUIM_Mccprefs_ConfigToGadgets:
        return mConfigToGadgets(cl, obj,
                                (struct MUIP_Mccprefs_ConfigToGadgets *)msg);
    case MUIM_Mccprefs_GadgetsToConfig:
        return mGadgetsToConfig(cl, obj,
                                (struct MUIP_Mccprefs_GadgetsToConfig *)msg);
    }
    return DoSuperMethodA(cl, obj, msg);
}
