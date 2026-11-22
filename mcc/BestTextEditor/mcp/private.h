#ifndef BESTTEXTEDITOR_MCP_PRIVATE_H
#define BESTTEXTEDITOR_MCP_PRIVATE_H

#include <exec/types.h>
#include <libraries/mui.h>
#include "BestTextEditorConfig.h"

/* Popimage attributes MUI 3.8, MUI 4 and MUI 5 all have but the public
 * headers leave out; NList.mcp and TextEditor.mcp use the same values */
#ifndef MUIA_Imagedisplay_Spec
#define MUIA_Imagedisplay_Spec 0x8042a547
#endif
#ifndef MUIA_Imageadjust_Type
#define MUIA_Imageadjust_Type 0x80422f2b
#endif
#ifndef MUIV_Imageadjust_Type_Background
#define MUIV_Imageadjust_Type_Background 2
#endif

struct BubbleGadgets {
    Object *side;
    Object *width;
    Object *background;
    Object *autoText;
    Object *text;
};

struct PrefsData {
    Object *textFont;
    Object *codeFont;
    Object *uniEnable;
    Object *uniFont;
    STRPTR *uniFamilies; /* ttengine's family list, shown by the Poplist */

    /* TrueType converter window, made the first time it is opened */
    Object *convApp;
    Object *convWin;
    Object *convFile;
    Object *convName;
    Object *convSize;
    Object *convChars;
    Object *convUseText;
    Object *convUseCode;
    Object *convUseUni;
    Object *convGauge;
    Object *convStatus;
    Object *convStart;
    Object *convClose;
    char convSuggested[32]; /* the name last filled in from the file */
    BOOL convBusy;
    BOOL convStop;
    Object *editBack;
    Object *editText;
    Object *readBack;
    Object *readText;
    Object *autoColors;
    Object *penGroup;
    Object *pens[BTE_CFG_PEN_COUNT];
    struct BubbleGadgets bubble[BESTTEXTEDITOR_MAX_BUBBLE_STYLES];
};

/* Methods the prefs object sends itself from its gadgets' notifications */
#define MUIM_BTEP_OpenConverter  (BestTextEditor_Dummy + 0x3f0)
#define MUIM_BTEP_CloseConverter (BestTextEditor_Dummy + 0x3f1)
#define MUIM_BTEP_Convert        (BestTextEditor_Dummy + 0x3f2)
#define MUIM_BTEP_FileChanged    (BestTextEditor_Dummy + 0x3f3)

/* BestTextEditorPrefs.c */
void prefsInitStrings(void);

/* library.c: the maths libraries the converter needs are open (OS3) */
BOOL prefsMathReady(void);

#if !defined(__AMIGAOS4__)
/* library.c: ttengine.library, to list the TrueType families (optional) */
extern struct Library *TTEngineBase;
#endif

/* catalog.c */
void prefsOpenCatalog(void);
void prefsCloseCatalog(void);

#endif
