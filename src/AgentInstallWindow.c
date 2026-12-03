#ifndef DAEMON
#include <libraries/asl.h>
#include <libraries/mui.h>
#include <proto/exec.h>
#include <proto/intuition.h>
#include <SDI_hook.h>
#include <string.h>
#include "agent.h"
#include "AgentInstallWindow.h"
#include "gui.h"

#ifndef MAKE_ID
#define MAKE_ID(a, b, c, d)                                                    \
    ((ULONG)(a) << 24 | (ULONG)(b) << 16 | (ULONG)(c) << 8 | (ULONG)(d))
#endif

static Object *installWindow = NULL;
static Object *downloadDrawerString = NULL;
static Object *installDrawerString = NULL;
static Object *installerCycle = NULL;
static Object *installCloseButton = NULL;
static STRPTR installerLabels[AGENT_INSTALLER_COUNT + 1] = {NULL};

/* Store a string gadget's drawer if it differs from the setting */
static void commitDrawer(Object *string, CONST_STRPTR current,
                         void (*store)(CONST_STRPTR)) {
    STRPTR text = NULL;
    if (string == NULL)
        return;
    get(string, MUIA_String_Contents, &text);
    if (text == NULL)
        text = (STRPTR) "";
    if (strcmp(text, current) != 0)
        store(text);
}

void commitAgentInstallWindow(void) {
    commitDrawer(downloadDrawerString, agentGetDownloadDrawer(),
                 agentSetDownloadDrawer);
    commitDrawer(installDrawerString, agentGetInstallDrawer(),
                 agentSetInstallDrawer);
}

HOOKPROTONHNONP(InstallCommitFunc, void) { commitAgentInstallWindow(); }
MakeHook(InstallCommitHook, InstallCommitFunc);

HOOKPROTONHNONP(InstallCloseFunc, void) {
    commitAgentInstallWindow();
    set(installWindow, MUIA_Window_Open, FALSE);
}
MakeHook(InstallCloseHook, InstallCloseFunc);

HOOKPROTONHNONP(InstallerModeFunc, void) {
    LONG active = 0;
    get(installerCycle, MUIA_Cycle_Active, &active);
    agentSetInstallerMode((AgentInstallerMode)active);
}
MakeHook(InstallerModeHook, InstallerModeFunc);

/* A string gadget with a button that picks a drawer */
static Object *drawerPopup(Object **stringOut, CONST_STRPTR title,
                           CONST_STRPTR help, CONST_STRPTR contents) {
    // clang-format off
    return PopaslObject,
        MUIA_ShortHelp, help,
        MUIA_Popasl_Type, ASL_FileRequest,
        ASLFR_TitleText, title,
        ASLFR_DrawersOnly, TRUE,
        MUIA_Popstring_String, *stringOut = StringObject,
            MUIA_Frame, MUIV_Frame_String,
            MUIA_CycleChain, TRUE,
            MUIA_String_Contents, contents,
            MUIA_String_MaxLen, AGENT_PATH_LENGTH,
        End,
        MUIA_Popstring_Button, PopButton(MUII_PopDrawer),
    End;
    // clang-format on
}

void createAgentInstallWindow(void) {
    if (installWindow != NULL)
        return;
    installerLabels[AGENT_INSTALLER_USER] = STRING_AGENT_INSTALLERS_USER;
    installerLabels[AGENT_INSTALLER_AGENT] = STRING_AGENT_INSTALLERS_AGENT;
    installerLabels[AGENT_INSTALLER_COUNT] = NULL;
    // clang-format off
    installWindow = WindowObject,
        MUIA_Window_Title, STRING_AGENT_INSTALL_WINDOW_TITLE,
        MUIA_Window_ID, MAKE_ID('A', 'G', 'I', 'N'),
        MUIA_HelpNode, "agent",
        MUIA_Window_CloseGadget, TRUE,
        MUIA_Window_DepthGadget, TRUE,
        MUIA_Window_DragBar, TRUE,
        MUIA_Window_SizeGadget, TRUE,
        MUIA_Window_Width, MUIV_Window_Width_Screen(35),
        WindowContents, VGroup,
            Child, ColGroup(2),
                Child, Label2(STRING_AGENT_DOWNLOAD_DRAWER),
                Child, drawerPopup(&downloadDrawerString,
                                   STRING_AGENT_SELECT_DOWNLOAD_DRAWER,
                                   STRING_AGENT_DOWNLOAD_DRAWER_HELP,
                                   agentGetDownloadDrawer()),
                Child, Label2(STRING_AGENT_INSTALL_DRAWER),
                Child, drawerPopup(&installDrawerString,
                                   STRING_AGENT_SELECT_INSTALL_DRAWER,
                                   STRING_AGENT_INSTALL_DRAWER_HELP,
                                   agentGetInstallDrawer()),
                Child, Label1(STRING_AGENT_INSTALLERS),
                Child, installerCycle = CycleObject,
                    MUIA_CycleChain, TRUE,
                    MUIA_ShortHelp, STRING_AGENT_INSTALLERS_HELP,
                    MUIA_Cycle_Entries, installerLabels,
                    MUIA_Cycle_Active, (LONG)agentGetInstallerMode(),
                End,
            End,
            Child, HGroup,
                Child, HSpace(0),
                Child, installCloseButton = MUI_MakeObject(MUIO_Button, STRING_SKILLS_CLOSE,
                    MUIA_CycleChain, TRUE,
                    MUIA_InputMode, MUIV_InputMode_RelVerify,
                TAG_DONE),
            End,
        End,
    End;
    // clang-format on
    if (installWindow == NULL)
        return;
    DoMethod(app, OM_ADDMEMBER, installWindow);
    DoMethod(downloadDrawerString, MUIM_Notify, MUIA_String_Acknowledge,
             MUIV_EveryTime, downloadDrawerString, 2, MUIM_CallHook,
             &InstallCommitHook);
    DoMethod(installDrawerString, MUIM_Notify, MUIA_String_Acknowledge,
             MUIV_EveryTime, installDrawerString, 2, MUIM_CallHook,
             &InstallCommitHook);
    DoMethod(installerCycle, MUIM_Notify, MUIA_Cycle_Active, MUIV_EveryTime,
             installerCycle, 2, MUIM_CallHook, &InstallerModeHook);
    DoMethod(installCloseButton, MUIM_Notify, MUIA_Pressed, FALSE,
             installCloseButton, 2, MUIM_CallHook, &InstallCloseHook);
    DoMethod(installWindow, MUIM_Notify, MUIA_Window_CloseRequest, TRUE,
             installWindow, 2, MUIM_CallHook, &InstallCloseHook);
}

void openAgentInstallWindow(void) {
    if (installWindow == NULL)
        return;
    /* A slash command may have changed them */
    set(downloadDrawerString, MUIA_String_Contents, agentGetDownloadDrawer());
    set(installDrawerString, MUIA_String_Contents, agentGetInstallDrawer());
    nnset(installerCycle, MUIA_Cycle_Active, (LONG)agentGetInstallerMode());
    set(installWindow, MUIA_Window_Open, TRUE);
}
#endif /* DAEMON */
