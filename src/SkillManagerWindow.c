#ifndef DAEMON
#include <libraries/asl.h>
#include <libraries/mui.h>
#include <mui/NList_mcc.h>
#include <mui/NListview_mcc.h>
#include <proto/asl.h>
#include <proto/dos.h>
#include <proto/exec.h>
#include <SDI_hook.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include "agent_internal.h"
#include "AgentPage.h"
#include "gui.h"
#include "MainWindow.h"
#include "SkillManagerWindow.h"

#ifndef MAKE_ID
#define MAKE_ID(a, b, c, d)                                                    \
    ((ULONG)(a) << 24 | (ULONG)(b) << 16 | (ULONG)(c) << 8 | (ULONG)(d))
#endif

/* One row of the list, in the local character set */
struct SkillRow {
    ULONG index;
    AgentSkillScope scope;
    UBYTE name[128];
    UBYTE description[512];
};

static Object *skillWindow = NULL;
static Object *skillList = NULL;
static Object *skillImportButton = NULL;
static Object *skillEditButton = NULL;
static Object *skillDeleteButton = NULL;
static Object *skillCloseButton = NULL;

/* Copy UTF-8 text into a row field in the local character set, without
 * anything the list would read as a format code */
static void copyLocal(STRPTR out, ULONG size, CONST_STRPTR utf8) {
    STRPTR local = agentToLocal(utf8);
    STRPTR p;
    strncpy(out, local != NULL ? local : "", size - 1);
    out[size - 1] = '\0';
    for (p = out; *p != '\0'; p++) {
        if (*p == '\33' || *p == '\n' || *p == '\r' || *p == '\t')
            *p = ' ';
    }
    if (local != NULL)
        FreeVec(local);
}

HOOKPROTONHNO(ConstructSkillRowFunc, APTR, struct NList_ConstructMessage *ncm) {
    struct SkillRow *source = (struct SkillRow *)ncm->entry;
    struct SkillRow *copy = AllocVec(sizeof(struct SkillRow), MEMF_ANY);
    if (copy != NULL && source != NULL)
        *copy = *source;
    return copy;
}
MakeHook(ConstructSkillRowHook, ConstructSkillRowFunc);

HOOKPROTONHNO(DestructSkillRowFunc, void, struct NList_DestructMessage *ndm) {
    if (ndm->entry != NULL)
        FreeVec(ndm->entry);
}
MakeHook(DestructSkillRowHook, DestructSkillRowFunc);

HOOKPROTONHNO(DisplaySkillRowFunc, void, struct NList_DisplayMessage *ndm) {
    struct SkillRow *row = (struct SkillRow *)ndm->entry;
    if (row == NULL) {
        /* The title row */
        ndm->strings[0] = (STRPTR)STRING_SKILLS_NAME;
        ndm->strings[1] = (STRPTR)STRING_SKILLS_SOURCE;
        ndm->strings[2] = (STRPTR)STRING_SKILLS_DESCRIPTION;
        return;
    }
    ndm->strings[0] = row->name;
    switch (row->scope) {
    case AGENT_SKILL_BUILT_IN:
        ndm->strings[1] = (STRPTR)STRING_SKILLS_BUILT_IN;
        break;
    case AGENT_SKILL_PROJECT:
        ndm->strings[1] = (STRPTR)STRING_SKILLS_PROJECT;
        break;
    default:
        ndm->strings[1] = (STRPTR)STRING_SKILLS_GLOBAL;
        break;
    }
    ndm->strings[2] = row->description;
}
MakeHook(DisplaySkillRowHook, DisplaySkillRowFunc);

/* The row the user picked, or NULL */
static struct SkillRow *activeRow(void) {
    struct SkillRow *row = NULL;
    if (skillList != NULL)
        DoMethod(skillList, MUIM_NList_GetEntry, MUIV_NList_GetEntry_Active,
                 &row);
    return row;
}

/* Built-in skills cannot be edited or deleted */
static void updateButtons(void) {
    struct SkillRow *row = activeRow();
    BOOL fixed = row == NULL || row->scope == AGENT_SKILL_BUILT_IN;
    if (skillEditButton != NULL)
        set(skillEditButton, MUIA_Disabled, fixed || isAROS);
    if (skillDeleteButton != NULL)
        set(skillDeleteButton, MUIA_Disabled, fixed);
}

/* Fill the list, keeping the named skill selected when it is there */
static void fillList(CONST_STRPTR selectName) {
    ULONG count;
    ULONG i;
    LONG select = MUIV_NList_Active_Off;
    if (skillList == NULL)
        return;
    agentReloadSkills();
    count = agentSkillCount();
    set(skillList, MUIA_NList_Quiet, TRUE);
    DoMethod(skillList, MUIM_NList_Clear);
    for (i = 0; i < count; i++) {
        struct SkillRow row;
        row.index = i;
        row.scope = agentSkillScope(i);
        copyLocal(row.name, sizeof(row.name), agentSkillName(i));
        copyLocal(row.description, sizeof(row.description),
                  agentSkillDescription(i));
        DoMethod(skillList, MUIM_NList_InsertSingle, &row,
                 MUIV_NList_Insert_Bottom);
        if (selectName != NULL && strcasecmp(row.name, selectName) == 0)
            select = (LONG)i;
    }
    set(skillList, MUIA_NList_Quiet, FALSE);
    set(skillList, MUIA_NList_Active, select);
    updateButtons();
}

static BOOL windowIsOpen(void) {
    LONG open = FALSE;
    if (skillWindow != NULL)
        get(skillWindow, MUIA_Window_Open, &open);
    return open ? TRUE : FALSE;
}

void refreshSkillManagerWindow(void) {
    struct SkillRow *row;
    UBYTE name[128];
    if (!windowIsOpen())
        return;
    row = activeRow();
    name[0] = '\0';
    if (row != NULL) {
        strncpy(name, row->name, sizeof(name) - 1);
        name[sizeof(name) - 1] = '\0';
    }
    fillList(name[0] != '\0' ? (CONST_STRPTR)name : NULL);
}

void openSkillManagerWindow(void) {
    if (skillWindow == NULL)
        return;
    set(skillWindow, MUIA_Window_Open, TRUE);
    fillList(NULL);
}

HOOKPROTONHNONP(SkillActiveFunc, void) { updateButtons(); }
MakeHook(SkillActiveHook, SkillActiveFunc);

HOOKPROTONHNONP(SkillImportFunc, void) {
    struct Window *window = NULL;
    struct FileRequester *fileReq =
        AllocAslRequestTags(ASL_FileRequest, TAG_END);
    if (fileReq == NULL)
        return;
    get(skillWindow, MUIA_Window_Window, &window);
    if (AslRequestTags(fileReq, ASLFR_Window, window, ASLFR_TitleText,
                       STRING_AGENT_SELECT_SKILL, ASLFR_RejectIcons, TRUE,
                       TAG_DONE)) {
        UBYTE source[AGENT_PATH_LENGTH];
        UBYTE name[108];
        strncpy(source, fileReq->fr_Drawer != NULL ? fileReq->fr_Drawer : "",
                sizeof(source) - 1);
        source[sizeof(source) - 1] = '\0';
        /* Choosing SKILL.md itself imports the drawer it is in, so the
         * files the skill refers to come along */
        if (fileReq->fr_File != NULL && strlen(fileReq->fr_File) > 0 &&
            strcasecmp(fileReq->fr_File, "SKILL.md") != 0)
            AddPart(source, fileReq->fr_File, sizeof(source));
        if (agentImportSkill(source, name, sizeof(name)))
            fillList(name);
        else
            displayError(STRING_AGENT_SKILL_IMPORT_FAILED);
    }
    FreeAslRequest(fileReq);
}
MakeHook(SkillImportHook, SkillImportFunc);

HOOKPROTONHNONP(SkillEditFunc, void) {
    struct SkillRow *row = activeRow();
    CONST_STRPTR file;
    if (row == NULL || row->scope == AGENT_SKILL_BUILT_IN || isAROS)
        return;
    file = agentSkillFile(row->index);
    if (file[0] != '\0')
        agentPageOpenEditor(file);
}
MakeHook(SkillEditHook, SkillEditFunc);

HOOKPROTONHNONP(SkillDeleteFunc, void) {
    struct SkillRow *row = activeRow();
    struct AgentBuffer body = {NULL, 0, 0};
    UBYTE message[512];
    CONST_STRPTR p;
    LONG answer;
    if (row == NULL || row->scope == AGENT_SKILL_BUILT_IN)
        return;
    snprintf(message, sizeof(message), STRING_SKILLS_DELETE_CONFIRM,
             row->name);
    /* The requester treats its text as a format string */
    for (p = message; *p != '\0'; p++) {
        if (*p == '%')
            agentBufferAppend(&body, "%");
        agentBufferAppendLength(&body, p, 1);
    }
    answer = MUI_Request(app, skillWindow,
#ifdef __MORPHOS__
                         NULL,
#else
                         MUIV_Requester_Image_Warning,
#endif
                         STRING_SKILLS_WINDOW_TITLE,
                         STRING_SKILLS_DELETE_BUTTONS,
                         body.data != NULL ? body.data : (STRPTR) "", TAG_DONE);
    agentBufferFree(&body);
    if (answer != 1)
        return;
    if (!agentDeleteSkill(row->index))
        displayError(STRING_SKILLS_DELETE_FAILED);
    fillList(NULL);
}
MakeHook(SkillDeleteHook, SkillDeleteFunc);

void createSkillManagerWindow(void) {
    if (skillWindow != NULL)
        return;
    // clang-format off
    skillWindow = WindowObject,
        MUIA_Window_Title, STRING_SKILLS_WINDOW_TITLE,
        MUIA_Window_ID, MAKE_ID('A', 'G', 'S', 'K'),
        MUIA_HelpNode, "agent",
        MUIA_Window_CloseGadget, TRUE,
        MUIA_Window_SizeGadget, TRUE,
        MUIA_Window_DepthGadget, TRUE,
        MUIA_Window_DragBar, TRUE,
        MUIA_Window_Width, MUIV_Window_Width_Screen(50),
        MUIA_Window_Height, MUIV_Window_Height_Screen(40),
        WindowContents, VGroup,
            Child, NListviewObject,
                MUIA_CycleChain, TRUE,
                MUIA_ShortHelp, STRING_SKILLS_HELP,
                MUIA_NListview_Horiz_ScrollBar, MUIV_NListview_HSB_Auto,
                MUIA_NListview_Vert_ScrollBar, MUIV_NListview_VSB_Auto,
                MUIA_NListview_NList, skillList = NListObject,
                    MUIA_NList_ConstructHook2, &ConstructSkillRowHook,
                    MUIA_NList_DestructHook2, &DestructSkillRowHook,
                    MUIA_NList_DisplayHook2, &DisplaySkillRowHook,
                    MUIA_NList_Format, "BAR,BAR,",
                    MUIA_NList_Title, TRUE,
                    MUIA_NList_AutoVisible, TRUE,
                End,
            End,
            Child, HGroup,
                Child, skillImportButton = MUI_MakeObject(MUIO_Button, STRING_SKILLS_IMPORT,
                    MUIA_CycleChain, TRUE,
                    MUIA_InputMode, MUIV_InputMode_RelVerify,
                TAG_DONE),
                Child, skillEditButton = MUI_MakeObject(MUIO_Button, STRING_SKILLS_EDIT,
                    MUIA_CycleChain, TRUE,
                    MUIA_InputMode, MUIV_InputMode_RelVerify,
                TAG_DONE),
                Child, skillDeleteButton = MUI_MakeObject(MUIO_Button, STRING_SKILLS_DELETE,
                    MUIA_CycleChain, TRUE,
                    MUIA_InputMode, MUIV_InputMode_RelVerify,
                TAG_DONE),
                Child, HSpace(0),
                Child, skillCloseButton = MUI_MakeObject(MUIO_Button, STRING_SKILLS_CLOSE,
                    MUIA_CycleChain, TRUE,
                    MUIA_InputMode, MUIV_InputMode_RelVerify,
                TAG_DONE),
            End,
        End,
    End;
    // clang-format on
    if (skillWindow == NULL)
        return;
    DoMethod(app, OM_ADDMEMBER, skillWindow);
    DoMethod(skillList, MUIM_Notify, MUIA_NList_Active, MUIV_EveryTime,
             skillList, 2, MUIM_CallHook, &SkillActiveHook);
    DoMethod(skillList, MUIM_Notify, MUIA_NList_DoubleClick, MUIV_EveryTime,
             skillList, 2, MUIM_CallHook, &SkillEditHook);
    DoMethod(skillImportButton, MUIM_Notify, MUIA_Pressed, FALSE,
             skillImportButton, 2, MUIM_CallHook, &SkillImportHook);
    DoMethod(skillEditButton, MUIM_Notify, MUIA_Pressed, FALSE,
             skillEditButton, 2, MUIM_CallHook, &SkillEditHook);
    DoMethod(skillDeleteButton, MUIM_Notify, MUIA_Pressed, FALSE,
             skillDeleteButton, 2, MUIM_CallHook, &SkillDeleteHook);
    DoMethod(skillCloseButton, MUIM_Notify, MUIA_Pressed, FALSE, skillWindow,
             3, MUIM_Set, MUIA_Window_Open, FALSE);
    DoMethod(skillWindow, MUIM_Notify, MUIA_Window_CloseRequest, TRUE,
             skillWindow, 3, MUIM_Set, MUIA_Window_Open, FALSE);
    updateButtons();
}
#endif /* DAEMON */
