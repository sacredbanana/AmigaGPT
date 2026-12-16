#include <libraries/mui.h>
#include "SettingsWindow.h"

/* The Chat and Image pages are compiled into the daemon as well, and they
 * refer to the window */
Object *settingsWindowObject = NULL;

#ifndef DAEMON
#include <libraries/asl.h>
#include <proto/exec.h>
#include <proto/intuition.h>
#include <SDI_hook.h>
#include <string.h>
#include "agent.h"
#include "AgentPage.h"
#include "AmigaGPTConfig.h"
#include "CustomServerSettingsRequesterWindow.h"
#include "gui.h"
#include "menu.h"
#include "SkillManagerWindow.h"
#include "SpeechProviderSettingsRequesterWindow.h"

#ifndef MAKE_ID
#define MAKE_ID(a, b, c, d)                                                    \
    ((ULONG)(a) << 24 | (ULONG)(b) << 16 | (ULONG)(c) << 8 | (ULONG)(d))
#endif

/* Some older MUI SDKs may not define this attribute */
#ifndef MUIA_Window_AutoAdjust
#define MUIA_Window_AutoAdjust TAG_IGNORE
#endif

#define AGENT_MODEL_LENGTH 128

static Object *settingsRegister = NULL;
static Object *settingsOkButton = NULL;
static Object *settingsCancelButton = NULL;
static STRPTR settingsPageTitles[SETTINGS_PAGE_COUNT + 1] = {NULL};

/* Speech page: the switch that is also in the Speech menu */
static Object *speechEnabledCheckmark = NULL;
static BOOL loadedSpeechEnabled = FALSE;
/* The ahi.device unit speech plays through */
static Object *ahiUnitCycle = NULL;
static STRPTR ahiUnitLabels[] = {"0", "1", "2", "3", NULL};

/* Connection page */
static Object *proxyEnabledCheckmark = NULL;
static Object *proxyHostString = NULL;
static Object *proxyPortString = NULL;
static Object *proxyUsesSSLCycle = NULL;
static Object *proxyRequiresAuthCycle = NULL;
static Object *proxyUsernameString = NULL;
static Object *proxyPasswordString = NULL;
static STRPTR proxySslOptions[3] = {NULL};
static STRPTR proxyAuthOptions[3] = {NULL};
static BOOL loadedProxyEnabled = FALSE;

/* Agent page */
static Object *agentModelString = NULL;
static Object *agentEffortCycle = NULL;
static Object *agentDownloadDrawerString = NULL;
static Object *agentInstallDrawerString = NULL;
static Object *agentInstallerCycle = NULL;
static Object *agentPreferHostToolsCheckmark = NULL;
static Object *agentInstructionsButton = NULL;
static Object *agentMcpButton = NULL;
static Object *agentSkillsButton = NULL;
static STRPTR agentEffortLabels[AGENT_EFFORT_COUNT + 1] = {NULL};
static STRPTR agentInstallerLabels[AGENT_INSTALLER_COUNT + 1] = {NULL};
/* What the Agent page showed when the window opened. A slash command can
 * change these while the window is open, so only what the user changed
 * here is stored. */
static UBYTE loadedAgentModel[AGENT_MODEL_LENGTH];
static UBYTE loadedDownloadDrawer[AGENT_PATH_LENGTH];
static UBYTE loadedInstallDrawer[AGENT_PATH_LENGTH];
static LONG loadedAgentEffort = 0;
static LONG loadedInstallerMode = 0;
static BOOL loadedPreferHostTools = TRUE;

static CONST_STRPTR nonNull(CONST_STRPTR s) { return s != NULL ? s : ""; }

static void copyString(STRPTR dest, CONST_STRPTR src, ULONG size) {
    strncpy(dest, nonNull(src), size - 1);
    dest[size - 1] = '\0';
}

static CONST_STRPTR stringContents(Object *string) {
    STRPTR text = NULL;
    if (string != NULL)
        get(string, MUIA_String_Contents, &text);
    return text != NULL ? text : "";
}

static LONG getLong(Object *obj, ULONG attr) {
    LONG value = 0;
    if (obj != NULL)
        get(obj, attr, &value);
    return value;
}

static void setMenuItemChecked(ULONG userData, BOOL checked) {
    Object *item;
    if (menuStrip == NULL)
        return;
    item = (Object *)DoMethod(menuStrip, MUIM_FindUData, userData);
    if (item != NULL)
        set(item, MUIA_Menuitem_Checked, checked);
}

/* A row with a checkmark followed by its label */
static Object *checkmarkRow(Object **checkmark, CONST_STRPTR label,
                            CONST_STRPTR help) {
    // clang-format off
    return HGroup,
        MUIA_ShortHelp, help,
        Child, *checkmark = MUI_MakeObject(MUIO_Checkmark, NULL),
        Child, LLabel1(label),
        Child, HSpace(0),
    End;
    // clang-format on
}

/* A string gadget with a button that picks a drawer */
static Object *drawerPopup(Object **stringOut, CONST_STRPTR title,
                           CONST_STRPTR help) {
    // clang-format off
    return PopaslObject,
        MUIA_ShortHelp, help,
        MUIA_Popasl_Type, ASL_FileRequest,
        ASLFR_TitleText, title,
        ASLFR_DrawersOnly, TRUE,
        MUIA_Popstring_String, *stringOut = StringObject,
            MUIA_Frame, MUIV_Frame_String,
            MUIA_CycleChain, TRUE,
            MUIA_String_MaxLen, AGENT_PATH_LENGTH,
        End,
        MUIA_Popstring_Button, PopButton(MUII_PopDrawer),
    End;
    // clang-format on
}

/*
 * Speech page: the speech profiles, with the Speech menu's switch above them
 */

static Object *createSpeechPage(void) {
    Object *profiles = createSpeechSettingsPage();
    if (profiles == NULL)
        return NULL;
    // clang-format off
    return VGroup,
        MUIA_HelpNode, "speechprofiles",
        Child, checkmarkRow(&speechEnabledCheckmark,
                            STRING_SETTINGS_SPEECH_ENABLED,
                            STRING_SETTINGS_SPEECH_ENABLED_HELP),
        Child, HGroup,
            MUIA_ShortHelp, STRING_SETTINGS_AHI_UNIT_HELP,
            Child, Label1(STRING_SETTINGS_AHI_UNIT),
            Child, ahiUnitCycle = CycleObject,
                MUIA_CycleChain, TRUE,
                MUIA_Cycle_Entries, ahiUnitLabels,
            End,
            Child, HSpace(0),
        End,
        Child, profiles,
    End;
    // clang-format on
}

static void loadSpeechPage(void) {
    loadedSpeechEnabled = configGetSpeechEnabled() ? TRUE : FALSE;
    set(speechEnabledCheckmark, MUIA_Selected, loadedSpeechEnabled);
    set(ahiUnitCycle, MUIA_Cycle_Active, (LONG)configGetAHIUnit());
    loadSpeechSettingsPage();
}

static BOOL commitSpeechPage(void) {
    BOOL enabled;
    if (!commitSpeechSettingsPage())
        return FALSE;
    /* Takes effect the next time speech plays: ahi.device is opened for
     * each playback */
    configSetAHIUnit((ULONG)getLong(ahiUnitCycle, MUIA_Cycle_Active));
    enabled = getLong(speechEnabledCheckmark, MUIA_Selected) ? TRUE : FALSE;
    if (enabled != loadedSpeechEnabled) {
        configSetSpeechEnabled(enabled);
        setMenuItemChecked(MENU_ITEM_SPEECH_ENABLED, enabled);
    }
    return TRUE;
}

/*
 * Connection page: the proxy server
 */

static Object *createConnectionPage(void) {
    proxySslOptions[0] = STRING_ENCRYPTION_NONE;
    proxySslOptions[1] = STRING_ENCRYPTION_SSL;
    proxySslOptions[2] = NULL;
    proxyAuthOptions[0] = STRING_AUTH_NONE;
    proxyAuthOptions[1] = STRING_AUTH_USER_PASS;
    proxyAuthOptions[2] = NULL;

    // clang-format off
    return VGroup,
        MUIA_HelpNode, "proxy",
        Child, VGroup,
            MUIA_Frame, MUIV_Frame_Group,
            MUIA_FrameTitle, STRING_PROXY_SETTINGS,
            Child, checkmarkRow(&proxyEnabledCheckmark,
                                STRING_SETTINGS_PROXY_ENABLED,
                                STRING_SETTINGS_PROXY_ENABLED_HELP),
            Child, ColGroup(2),
                Child, Label2(STRING_PROXY_HOST),
                Child, proxyHostString = StringObject,
                    MUIA_Frame, MUIV_Frame_String,
                    MUIA_CycleChain, TRUE,
                End,
                Child, Label2(STRING_PROXY_PORT),
                Child, proxyPortString = StringObject,
                    MUIA_Frame, MUIV_Frame_String,
                    MUIA_CycleChain, TRUE,
                    MUIA_String_Accept, "0123456789",
                    MUIA_String_MaxLen, 6,
                End,
                Child, Label1(STRING_PROXY_ENCRYPTION),
                Child, proxyUsesSSLCycle = CycleObject,
                    MUIA_CycleChain, TRUE,
                    MUIA_Cycle_Entries, proxySslOptions,
                End,
                Child, Label1(STRING_PROXY_AUTH),
                Child, proxyRequiresAuthCycle = CycleObject,
                    MUIA_CycleChain, TRUE,
                    MUIA_Cycle_Entries, proxyAuthOptions,
                End,
                Child, Label2(STRING_USERNAME),
                Child, proxyUsernameString = StringObject,
                    MUIA_Frame, MUIV_Frame_String,
                    MUIA_CycleChain, TRUE,
                End,
                Child, Label2(STRING_PASSWORD),
                Child, proxyPasswordString = StringObject,
                    MUIA_Frame, MUIV_Frame_String,
                    MUIA_CycleChain, TRUE,
                    MUIA_String_Secret, TRUE,
                End,
            End,
        End,
        Child, VSpace(0),
    End;
    // clang-format on
}

static void loadConnectionPage(void) {
    BOOL requiresAuth = configGetProxyRequiresAuth() ? TRUE : FALSE;
    loadedProxyEnabled = configGetProxyEnabled() ? TRUE : FALSE;
    set(proxyEnabledCheckmark, MUIA_Selected, loadedProxyEnabled);
    set(proxyHostString, MUIA_String_Contents, nonNull(configGetProxyHost()));
    set(proxyPortString, MUIA_String_Integer, (LONG)configGetProxyPort());
    set(proxyUsesSSLCycle, MUIA_Cycle_Active,
        configGetProxyUsesSSL() ? 1 : 0);
    set(proxyRequiresAuthCycle, MUIA_Cycle_Active, requiresAuth ? 1 : 0);
    set(proxyUsernameString, MUIA_String_Contents,
        nonNull(configGetProxyUsername()));
    set(proxyPasswordString, MUIA_String_Contents,
        nonNull(configGetProxyPassword()));
    set(proxyUsernameString, MUIA_Disabled, !requiresAuth);
    set(proxyPasswordString, MUIA_Disabled, !requiresAuth);
}

static BOOL commitConnectionPage(void) {
    BOOL enabled;
    LONG port = getLong(proxyPortString, MUIA_String_Integer);
    if (port < 0 || port > 65535) {
        displayError(STRING_ERROR_INVALID_PORT);
        set(settingsWindowObject, MUIA_Window_ActiveObject, proxyPortString);
        return FALSE;
    }
    configSetProxyHost(stringContents(proxyHostString));
    configSetProxyPort(port);
    configSetProxyUsesSSL(getLong(proxyUsesSSLCycle, MUIA_Cycle_Active) == 1);
    configSetProxyRequiresAuth(
        getLong(proxyRequiresAuthCycle, MUIA_Cycle_Active) == 1);
    configSetProxyUsername(stringContents(proxyUsernameString));
    configSetProxyPassword(stringContents(proxyPasswordString));
    enabled = getLong(proxyEnabledCheckmark, MUIA_Selected) ? TRUE : FALSE;
    if (enabled != loadedProxyEnabled)
        configSetProxyEnabled(enabled);
    return TRUE;
}

/*
 * Agent page
 */

HOOKPROTONHNONP(AgentInstructionsFunc, void) { agentPageEditInstructions(); }
MakeHook(AgentInstructionsHook, AgentInstructionsFunc);

HOOKPROTONHNONP(AgentMcpFunc, void) { agentPageEditMcp(); }
MakeHook(AgentMcpHook, AgentMcpFunc);

HOOKPROTONHNONP(AgentSkillsFunc, void) { openSkillManagerWindow(); }
MakeHook(AgentSkillsHook, AgentSkillsFunc);

static Object *createAgentSettingsPage(void) {
    agentEffortLabels[AGENT_EFFORT_DEFAULT] = STRING_AGENT_EFFORT_DEFAULT;
    agentEffortLabels[AGENT_EFFORT_LOW] = STRING_AGENT_EFFORT_LOW;
    agentEffortLabels[AGENT_EFFORT_MEDIUM] = STRING_AGENT_EFFORT_MEDIUM;
    agentEffortLabels[AGENT_EFFORT_HIGH] = STRING_AGENT_EFFORT_HIGH;
    agentEffortLabels[AGENT_EFFORT_COUNT] = NULL;
    agentInstallerLabels[AGENT_INSTALLER_USER] = STRING_AGENT_INSTALLERS_USER;
    agentInstallerLabels[AGENT_INSTALLER_AGENT] =
        STRING_AGENT_INSTALLERS_AGENT;
    agentInstallerLabels[AGENT_INSTALLER_COUNT] = NULL;

    // clang-format off
    return VGroup,
        MUIA_HelpNode, "agent",
        Child, ColGroup(2),
            MUIA_Frame, MUIV_Frame_Group,
            Child, Label2(STRING_AGENT_MODEL),
            Child, agentModelString = StringObject,
                MUIA_Frame, MUIV_Frame_String,
                MUIA_CycleChain, TRUE,
                MUIA_String_MaxLen, AGENT_MODEL_LENGTH,
                MUIA_ShortHelp, STRING_AGENT_MODEL_HELP,
            End,
            Child, Label1(STRING_AGENT_EFFORT),
            Child, agentEffortCycle = CycleObject,
                MUIA_CycleChain, TRUE,
                MUIA_Cycle_Entries, agentEffortLabels,
            End,
            Child, Label1(STRING_AGENT_PREFER_HOST_TOOLS),
            Child, HGroup,
                MUIA_ShortHelp, STRING_AGENT_PREFER_HOST_TOOLS_HELP,
                Child, agentPreferHostToolsCheckmark = MUI_MakeObject(MUIO_Checkmark, NULL),
                Child, HSpace(0),
            End,
        End,
        Child, ColGroup(2),
            MUIA_Frame, MUIV_Frame_Group,
            MUIA_FrameTitle, STRING_AGENT_INSTALL_WINDOW_TITLE,
            Child, Label2(STRING_AGENT_DOWNLOAD_DRAWER),
            Child, drawerPopup(&agentDownloadDrawerString,
                               STRING_AGENT_SELECT_DOWNLOAD_DRAWER,
                               STRING_AGENT_DOWNLOAD_DRAWER_HELP),
            Child, Label2(STRING_AGENT_INSTALL_DRAWER),
            Child, drawerPopup(&agentInstallDrawerString,
                               STRING_AGENT_SELECT_INSTALL_DRAWER,
                               STRING_AGENT_INSTALL_DRAWER_HELP),
            Child, Label1(STRING_AGENT_INSTALLERS),
            Child, agentInstallerCycle = CycleObject,
                MUIA_CycleChain, TRUE,
                MUIA_ShortHelp, STRING_AGENT_INSTALLERS_HELP,
                MUIA_Cycle_Entries, agentInstallerLabels,
            End,
        End,
        Child, HGroup,
            Child, agentInstructionsButton = MUI_MakeObject(MUIO_Button, STRING_AGENT_INSTRUCTIONS,
                MUIA_CycleChain, TRUE,
                MUIA_InputMode, MUIV_InputMode_RelVerify,
            TAG_DONE),
            Child, agentMcpButton = MUI_MakeObject(MUIO_Button, STRING_AGENT_MCP_SERVERS,
                MUIA_CycleChain, TRUE,
                MUIA_InputMode, MUIV_InputMode_RelVerify,
            TAG_DONE),
            Child, agentSkillsButton = MUI_MakeObject(MUIO_Button, STRING_AGENT_SKILLS,
                MUIA_CycleChain, TRUE,
                MUIA_InputMode, MUIV_InputMode_RelVerify,
            TAG_DONE),
        End,
        Child, VSpace(0),
    End;
    // clang-format on
}

static void loadAgentPage(void) {
    copyString(loadedAgentModel, agentGetModel(), sizeof(loadedAgentModel));
    copyString(loadedDownloadDrawer, agentGetDownloadDrawer(),
               sizeof(loadedDownloadDrawer));
    copyString(loadedInstallDrawer, agentGetInstallDrawer(),
               sizeof(loadedInstallDrawer));
    loadedAgentEffort = (LONG)agentGetEffort();
    loadedInstallerMode = (LONG)agentGetInstallerMode();
    loadedPreferHostTools = agentGetPreferHostTools();

    set(agentModelString, MUIA_String_Contents, loadedAgentModel);
    set(agentEffortCycle, MUIA_Cycle_Active, loadedAgentEffort);
    set(agentDownloadDrawerString, MUIA_String_Contents, loadedDownloadDrawer);
    set(agentInstallDrawerString, MUIA_String_Contents, loadedInstallDrawer);
    set(agentInstallerCycle, MUIA_Cycle_Active, loadedInstallerMode);
    set(agentPreferHostToolsCheckmark, MUIA_Selected, loadedPreferHostTools);
    /* Only an emulated Amiga with Host-Tools has a host to prefer */
    set(agentPreferHostToolsCheckmark, MUIA_Disabled,
        !agentHostToolsAvailable());
    /* There is no editor window on AROS */
    set(agentInstructionsButton, MUIA_Disabled, !agentPageCanEdit());
    set(agentMcpButton, MUIA_Disabled, !agentPageCanEdit());
}

static BOOL commitAgentPage(void) {
    CONST_STRPTR text;
    LONG value;

    text = stringContents(agentModelString);
    if (strcmp(text, loadedAgentModel) != 0)
        agentSetModel(text);
    text = stringContents(agentDownloadDrawerString);
    if (strcmp(text, loadedDownloadDrawer) != 0)
        agentSetDownloadDrawer(text);
    text = stringContents(agentInstallDrawerString);
    if (strcmp(text, loadedInstallDrawer) != 0)
        agentSetInstallDrawer(text);
    value = getLong(agentEffortCycle, MUIA_Cycle_Active);
    if (value != loadedAgentEffort)
        agentSetEffort((AgentEffort)value);
    value = getLong(agentInstallerCycle, MUIA_Cycle_Active);
    if (value != loadedInstallerMode)
        agentSetInstallerMode((AgentInstallerMode)value);
    value = getLong(agentPreferHostToolsCheckmark, MUIA_Selected) ? TRUE : FALSE;
    if ((BOOL)value != loadedPreferHostTools)
        agentSetPreferHostTools((BOOL)value);
    return TRUE;
}

/*
 * The window
 */

static LONG activeSettingsPage(void) {
    return getLong(settingsRegister, MUIA_Group_ActivePage);
}

/* The Chat and Image pages share their code, which acts on the page that is
 * showing */
static void followActiveSettingsPage(void) {
    LONG page = activeSettingsPage();
    if (page == SETTINGS_PAGE_CHAT || page == SETTINGS_PAGE_IMAGE)
        showProviderSettingsPage(page == SETTINGS_PAGE_IMAGE);
}

HOOKPROTONHNONP(SettingsPageChangedFunc, void) { followActiveSettingsPage(); }
MakeHook(SettingsPageChangedHook, SettingsPageChangedFunc);

static BOOL commitSettingsPage(LONG page) {
    switch (page) {
    case SETTINGS_PAGE_CHAT:
        return commitChatProviderSettingsPage();
    case SETTINGS_PAGE_IMAGE:
        return commitImageProviderSettingsPage();
    case SETTINGS_PAGE_SPEECH:
        return commitSpeechPage();
    case SETTINGS_PAGE_CONNECTION:
        return commitConnectionPage();
    case SETTINGS_PAGE_AGENT:
        return commitAgentPage();
    default:
        return TRUE;
    }
}

/* Store every page. A page with a field that is not valid is shown, and the
 * window stays open so it can be corrected. The pages stored before it keep
 * their new settings: storing them again does no harm. */
HOOKPROTONHNONP(SettingsOkFunc, void) {
    for (LONG page = 0; page < SETTINGS_PAGE_COUNT; page++) {
        if (!commitSettingsPage(page)) {
            set(settingsRegister, MUIA_Group_ActivePage, page);
            return;
        }
    }
    set(settingsWindowObject, MUIA_Window_Open, FALSE);
}
MakeHook(SettingsOkHook, SettingsOkFunc);

/* Nothing is stored before OK, and every page is filled again when the
 * window next opens */
HOOKPROTONHNONP(SettingsCancelFunc, void) {
    set(settingsWindowObject, MUIA_Window_Open, FALSE);
}
MakeHook(SettingsCancelHook, SettingsCancelFunc);

LONG createSettingsWindow(void) {
    Object *chatPage, *imagePage, *speechPage, *connectionPage, *agentPage;

    if (settingsWindowObject != NULL)
        return RETURN_OK;

    settingsPageTitles[SETTINGS_PAGE_CHAT] = STRING_MENU_CHAT;
    settingsPageTitles[SETTINGS_PAGE_IMAGE] = STRING_MENU_IMAGE;
    settingsPageTitles[SETTINGS_PAGE_SPEECH] = STRING_MENU_SPEECH;
    settingsPageTitles[SETTINGS_PAGE_CONNECTION] = STRING_MENU_CONNECTION;
    settingsPageTitles[SETTINGS_PAGE_AGENT] = STRING_MENU_AGENT;
    settingsPageTitles[SETTINGS_PAGE_COUNT] = NULL;

    chatPage = createChatProviderSettingsPage();
    imagePage = createImageProviderSettingsPage();
    speechPage = createSpeechPage();
    connectionPage = createConnectionPage();
    agentPage = createAgentSettingsPage();

    // clang-format off
    settingsWindowObject = WindowObject,
        MUIA_Window_Title, STRING_SETTINGS_WINDOW_TITLE,
        MUIA_Window_ID, MAKE_ID('S', 'E', 'T', 'S'),
        MUIA_HelpNode, "settings",
        MUIA_Window_CloseGadget, TRUE,
        MUIA_Window_DepthGadget, TRUE,
        MUIA_Window_DragBar, TRUE,
        MUIA_Window_SizeGadget, TRUE,
        /* Profiles show and hide groups: keep the window's size */
        MUIA_Window_AutoAdjust, FALSE,
        MUIA_Window_LeftEdge, MUIV_Window_LeftEdge_Centered,
        MUIA_Window_TopEdge, MUIV_Window_TopEdge_Centered,
        MUIA_Window_Width, MUIV_Window_Width_Screen(80),
        MUIA_Window_Height, MUIV_Window_Height_Screen(80),
        WindowContents, VGroup,
            Child, settingsRegister = RegisterGroup(settingsPageTitles),
                MUIA_Register_Frame, TRUE,
                MUIA_CycleChain, TRUE,
                Child, chatPage,
                Child, imagePage,
                Child, speechPage,
                Child, connectionPage,
                Child, agentPage,
            End,
            Child, HGroup,
                Child, settingsOkButton = MUI_MakeObject(MUIO_Button, STRING_OK,
                    MUIA_CycleChain, TRUE,
                    MUIA_InputMode, MUIV_InputMode_RelVerify,
                TAG_DONE),
                Child, HSpace(0),
                Child, settingsCancelButton = MUI_MakeObject(MUIO_Button, STRING_CANCEL,
                    MUIA_CycleChain, TRUE,
                    MUIA_InputMode, MUIV_InputMode_RelVerify,
                TAG_DONE),
            End,
        End,
    End;
    // clang-format on

    /* A NULL child makes the whole window fail, and the objects that were
     * made are freed with it */
    if (settingsWindowObject == NULL) {
        displayError(STRING_ERROR_SETTINGS_WINDOW);
        return RETURN_ERROR;
    }
    DoMethod(app, OM_ADDMEMBER, settingsWindowObject);

    DoMethod(settingsRegister, MUIM_Notify, MUIA_Group_ActivePage,
             MUIV_EveryTime, MUIV_Notify_Application, 2, MUIM_CallHook,
             &SettingsPageChangedHook);
    DoMethod(settingsOkButton, MUIM_Notify, MUIA_Pressed, FALSE,
             MUIV_Notify_Application, 2, MUIM_CallHook, &SettingsOkHook);
    DoMethod(settingsCancelButton, MUIM_Notify, MUIA_Pressed, FALSE,
             MUIV_Notify_Application, 2, MUIM_CallHook, &SettingsCancelHook);
    DoMethod(settingsWindowObject, MUIM_Notify, MUIA_Window_CloseRequest, TRUE,
             MUIV_Notify_Application, 2, MUIM_CallHook, &SettingsCancelHook);

    DoMethod(proxyRequiresAuthCycle, MUIM_Notify, MUIA_Cycle_Active,
             MUIV_EveryTime, proxyUsernameString, 3, MUIM_Set, MUIA_Disabled,
             MUIV_NotTriggerValue);
    DoMethod(proxyRequiresAuthCycle, MUIM_Notify, MUIA_Cycle_Active,
             MUIV_EveryTime, proxyPasswordString, 3, MUIM_Set, MUIA_Disabled,
             MUIV_NotTriggerValue);
    DoMethod(agentInstructionsButton, MUIM_Notify, MUIA_Pressed, FALSE,
             MUIV_Notify_Application, 2, MUIM_CallHook,
             &AgentInstructionsHook);
    DoMethod(agentMcpButton, MUIM_Notify, MUIA_Pressed, FALSE,
             MUIV_Notify_Application, 2, MUIM_CallHook, &AgentMcpHook);
    DoMethod(agentSkillsButton, MUIM_Notify, MUIA_Pressed, FALSE,
             MUIV_Notify_Application, 2, MUIM_CallHook, &AgentSkillsHook);

    showProviderSettingsPage(FALSE);
    return RETURN_OK;
}

void openSettingsWindow(LONG page) {
    LONG isOpen = FALSE;

    if (settingsWindowObject == NULL)
        return;

    get(settingsWindowObject, MUIA_Window_Open, &isOpen);
    if (!isOpen) {
        loadChatProviderSettingsPage();
        loadImageProviderSettingsPage();
        loadSpeechPage();
        loadConnectionPage();
        loadAgentPage();
    }
    if (page >= 0 && page < SETTINGS_PAGE_COUNT)
        set(settingsRegister, MUIA_Group_ActivePage, page);
    /* Setting the page it already shows sends no notification */
    followActiveSettingsPage();

    if (isOpen) {
        DoMethod(settingsWindowObject, MUIM_Window_ToFront);
        set(settingsWindowObject, MUIA_Window_Activate, TRUE);
    } else {
        set(settingsWindowObject, MUIA_Window_Open, TRUE);
    }
}
#endif /* DAEMON */
