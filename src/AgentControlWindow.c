#ifndef DAEMON
#include <intuition/intuitionbase.h>
#include <libraries/mui.h>
#include <proto/dos.h>
#include <proto/exec.h>
#include <proto/intuition.h>
#include <SDI_hook.h>
#include <stdio.h>
#include <string.h>
#include "agent_internal.h"
#include "AgentControlWindow.h"
#include "gui.h"
#include "MainWindow.h"

/**
 * While the agent operates the desktop, AmigaGPT's own windows are closed so
 * the agent sees and clicks what is underneath. This small window stays
 * open instead: it says that the agent is in control, shows what it is
 * doing, takes a message for it and stops it.
 *
 * The agent loop runs on the GUI task and pumps MUI input while it waits
 * for the network, so the window answers without a task of its own. While
 * the user is writing a message the agent holds back its clicks and keys,
 * which would otherwise take the focus away or land in the message.
 **/

#ifndef MAKE_ID
#define MAKE_ID(a, b, c, d)                                                    \
    ((ULONG)(a) << 24 | (ULONG)(b) << 16 | (ULONG)(c) << 8 | (ULONG)(d))
#endif

/* How many of the program's windows can be put away at once */
#define CONTROL_MAX_HIDDEN 32
/* How much of the agent's current step is shown, in characters */
#define CONTROL_ACTIVITY_LENGTH 100

static Object *controlWindowObject = NULL;
static Object *controlActivityText = NULL;
static Object *controlMessageString = NULL;
static Object *controlSendButton = NULL;
static Object *controlStopButton = NULL;

static Object *hiddenWindows[CONTROL_MAX_HIDDEN];
static ULONG hiddenCount = 0;
/* The control window could not open, so the program was iconified as
 * before instead */
static BOOL iconifiedInstead = FALSE;
/* The window the agent last worked in, given the focus back after the user
 * wrote a message */
static struct Window *agentFocusWindow = NULL;
/* What the user wrote and the agent has not read yet, UTF-8 */
static struct AgentBuffer pendingMessage = {NULL, 0, 0};
/* The agent's current step, in the local character set */
static UBYTE lastActivity[CONTROL_ACTIVITY_LENGTH + 4];

static struct Window *controlIntuitionWindow(void) {
    struct Window *window = NULL;
    IPTR open = FALSE;
    if (controlWindowObject == NULL)
        return NULL;
    get(controlWindowObject, MUIA_Window_Open, &open);
    if (!open)
        return NULL;
    get(controlWindowObject, MUIA_Window_Window, &window);
    return window;
}

static struct Window *activeWindow(void) {
    return ((struct IntuitionBase *)IntuitionBase)->ActiveWindow;
}

static void showControlText(CONST_STRPTR text) {
    if (controlActivityText != NULL)
        set(controlActivityText, MUIA_Text_Contents, text != NULL ? text : "");
}

/* The window is still open somewhere, so it is safe to activate */
static BOOL windowExists(struct Window *target) {
    struct Screen *screen;
    struct Window *window;
    BOOL found = FALSE;
    ULONG lock;
    if (target == NULL)
        return FALSE;
    lock = LockIBase(0);
    for (screen = ((struct IntuitionBase *)IntuitionBase)->FirstScreen;
         screen != NULL && !found; screen = screen->NextScreen) {
        for (window = screen->FirstWindow; window != NULL;
             window = window->NextWindow) {
            if (window == target) {
                found = TRUE;
                break;
            }
        }
    }
    UnlockIBase(lock);
    return found;
}

/* Give the focus back to the window the agent was working in.
 * @return FALSE when there is no such window any more */
static BOOL restoreAgentFocus(void) {
    struct Window *own = controlIntuitionWindow();
    if (own == NULL || activeWindow() != own)
        return TRUE;
    if (!windowExists(agentFocusWindow))
        return FALSE;
    ActivateWindow(agentFocusWindow);
    /* Activation happens when Intuition next handles input */
    Delay(5);
    return TRUE;
}

/* The user has the control window active and is writing in it */
static BOOL userIsWriting(void) {
    struct Window *own = controlIntuitionWindow();
    Object *activeObject = NULL;
    STRPTR contents = NULL;
    if (own == NULL || activeWindow() != own)
        return FALSE;
    get(controlWindowObject, MUIA_Window_ActiveObject, &activeObject);
    get(controlMessageString, MUIA_String_Contents, &contents);
    return activeObject == controlMessageString ||
           (contents != NULL && contents[0] != '\0');
}

HOOKPROTONHNONP(ControlSendFunc, void) {
    STRPTR contents = NULL;
    STRPTR copy;
    STRPTR start;
    STRPTR end;
    STRPTR utf8;

    get(controlMessageString, MUIA_String_Contents, &contents);
    if (contents == NULL)
        return;
    copy = agentDuplicate(contents);
    if (copy == NULL)
        return;
    for (start = copy; *start == ' ' || *start == '\t'; start++)
        ;
    end = start + strlen(start);
    while (end > start && (end[-1] == ' ' || end[-1] == '\t'))
        *--end = '\0';
    if (start[0] == '\0') {
        FreeVec(copy);
        return;
    }
    /* The string gadget gives the local character set; the agent works in
     * UTF-8 */
    utf8 = agentToUtf8(start);
    FreeVec(copy);
    if (utf8 == NULL)
        return;
    if (pendingMessage.length > 0)
        agentBufferAppend(&pendingMessage, "\n\n");
    agentBufferAppend(&pendingMessage, utf8);
    FreeVec(utf8);

    set(controlMessageString, MUIA_String_Contents, "");
    set(controlWindowObject, MUIA_Window_ActiveObject,
        MUIV_Window_ActiveObject_None);
    showControlText(STRING_AGENT_CONTROL_QUEUED);
    /* The agent carries on where it was */
    restoreAgentFocus();
}
MakeHook(ControlSendHook, ControlSendFunc);

HOOKPROTONHNONP(ControlStopFunc, void) {
    cancelActiveRequest();
    set(controlStopButton, MUIA_Disabled, TRUE);
    showControlText(STRING_AGENT_CONTROL_STOPPING);
}
MakeHook(ControlStopHook, ControlStopFunc);

/* ------------------------------------------------------------------------
 * Hooks for the agent
 * ---------------------------------------------------------------------- */

static void controlBegin(void) {
    Object *windows[CONTROL_MAX_HIDDEN];
    struct List *list = NULL;
    UBYTE label[96];
    ULONG count = 0;
    ULONG i;
    IPTR open = FALSE;

    hiddenCount = 0;
    iconifiedInstead = FALSE;
    agentFocusWindow = NULL;
    if (app == NULL)
        return;
    if (controlWindowObject == NULL) {
        set(app, MUIA_Application_Iconified, TRUE);
        iconifiedInstead = TRUE;
        return;
    }

    /* Every open window of the program goes, except this one. They are
     * collected first so the list does not change while it is walked */
    get(app, MUIA_Application_WindowList, &list);
    if (list != NULL) {
        APTR state = list->lh_Head;
        Object *window;
        while ((window = NextObject(&state)) != NULL &&
               count < CONTROL_MAX_HIDDEN) {
            IPTR windowOpen = FALSE;
            if (window == controlWindowObject)
                continue;
            get(window, MUIA_Window_Open, &windowOpen);
            if (windowOpen)
                windows[count++] = window;
        }
    } else if (mainWindowObject != NULL) {
        windows[count++] = mainWindowObject;
    }
    for (i = 0; i < count; i++) {
        set(windows[i], MUIA_Window_Open, FALSE);
        hiddenWindows[hiddenCount++] = windows[i];
    }

    snprintf(label, sizeof(label), "\33P[%ld]%s", (LONG)redPen, STRING_STOP);
    set(controlStopButton, MUIA_Text_Contents, label);
    set(controlStopButton, MUIA_Disabled, FALSE);
    set(controlMessageString, MUIA_String_Contents, "");
    /* The step that needs the desktop was announced before this opened */
    if (pendingMessage.length > 0)
        showControlText(STRING_AGENT_CONTROL_QUEUED);
    else if (lastActivity[0] != '\0')
        showControlText((CONST_STRPTR)lastActivity);
    else
        showControlText(STRING_AGENT_CONTROL_STARTING);
    set(controlWindowObject, MUIA_Window_Open, TRUE);
    get(controlWindowObject, MUIA_Window_Open, &open);
    if (!open) {
        /* Without it the user could not get back in, so the program is
         * iconified as it was before this window existed */
        for (i = 0; i < hiddenCount; i++)
            set(hiddenWindows[i], MUIA_Window_Open, TRUE);
        hiddenCount = 0;
        set(app, MUIA_Application_Iconified, TRUE);
        iconifiedInstead = TRUE;
    }
}

static void controlEnd(void) {
    ULONG i;
    if (app == NULL)
        return;
    if (iconifiedInstead) {
        set(app, MUIA_Application_Iconified, FALSE);
        iconifiedInstead = FALSE;
        return;
    }
    if (controlWindowObject != NULL)
        set(controlWindowObject, MUIA_Window_Open, FALSE);
    for (i = 0; i < hiddenCount; i++)
        set(hiddenWindows[i], MUIA_Window_Open, TRUE);
    hiddenCount = 0;
    agentFocusWindow = NULL;
    lastActivity[0] = '\0';
}

static void controlActivity(CONST_STRPTR text) {
    STRPTR local;
    ULONG length = 0;
    CONST_STRPTR p;
    if (controlWindowObject == NULL || text == NULL)
        return;
    local = agentToLocal(text);
    if (local == NULL)
        return;
    /* The first line that says something, without the codes a text object
     * would read as formatting */
    for (p = local; *p == '\n' || *p == '\r' || *p == ' '; p++)
        ;
    for (; *p != '\0' && *p != '\n' && *p != '\r'; p++) {
        if (length >= CONTROL_ACTIVITY_LENGTH) {
            strcpy(lastActivity + length, "...");
            length += 3;
            break;
        }
        lastActivity[length++] = *p == '\33' ? ' ' : *p;
    }
    lastActivity[length] = '\0';
    FreeVec(local);
    /* A message waiting for the agent stays on show until it is read */
    if (controlIntuitionWindow() != NULL && pendingMessage.length == 0 &&
        !userIsWriting())
        showControlText(lastActivity);
}

static AgentInputState controlBeforeInput(BOOL keyboard) {
    struct Window *own = controlIntuitionWindow();
    if (own == NULL)
        return isRequestCancelled() ? AGENT_INPUT_STOPPED : AGENT_INPUT_GO;
    if (userIsWriting()) {
        showControlText(STRING_AGENT_CONTROL_WAITING);
        while (userIsWriting() && !isRequestCancelled()) {
            pumpRequestEvents();
            Delay(2);
        }
        if (!isRequestCancelled() && pendingMessage.length == 0)
            showControlText(lastActivity);
    }
    if (isRequestCancelled())
        return AGENT_INPUT_STOPPED;
    /* Typed keys go to the active window, which must not be this one */
    if (keyboard && activeWindow() == own && !restoreAgentFocus())
        return AGENT_INPUT_NO_FOCUS;
    return AGENT_INPUT_GO;
}

static void controlAfterInput(void) {
    struct Window *own = controlIntuitionWindow();
    struct Window *active = activeWindow();
    if (own == NULL)
        return;
    if (active != NULL && active != own)
        agentFocusWindow = active;
    /* A window the agent opened or brought forward may cover this one, and
     * the user must always be able to reach Stop */
    WindowToFront(own);
}

static struct Window *controlWindowForAgent(void) {
    return controlIntuitionWindow();
}

static STRPTR controlTakeMessage(void) {
    STRPTR message = pendingMessage.data;
    if (pendingMessage.length == 0)
        return NULL;
    pendingMessage.data = NULL;
    pendingMessage.length = 0;
    pendingMessage.capacity = 0;
    if (controlIntuitionWindow() != NULL)
        showControlText(STRING_AGENT_CONTROL_DELIVERED);
    return message;
}

/* ------------------------------------------------------------------------
 * Creation
 * ---------------------------------------------------------------------- */

/* MUI_MakeObject(MUIO_Button) takes only the label, so a button that needs
 * a weight or bubble help is built from its parts */
static Object *makeButton(CONST_STRPTR label, CONST_STRPTR help,
                          LONG weight) {
    // clang-format off
    return TextObject,
        ButtonFrame,
        MUIA_Font, MUIV_Font_Button,
        MUIA_Background, MUII_ButtonBack,
        MUIA_InputMode, MUIV_InputMode_RelVerify,
        MUIA_Text_PreParse, "\33c",
        MUIA_Text_Contents, label,
        MUIA_CycleChain, TRUE,
        MUIA_HorizWeight, weight,
        help != NULL ? MUIA_ShortHelp : TAG_IGNORE, help,
    End;
    // clang-format on
}

void createAgentControlWindow(void) {
    static const struct AgentDesktopHooks hooks = {
        controlBegin,      controlEnd,
        controlActivity,   controlBeforeInput,
        controlAfterInput, controlWindowForAgent,
        controlTakeMessage};
    LONG leftEdge = MUIV_Window_LeftEdge_Centered;

    if (controlWindowObject == NULL && app != NULL) {
#ifdef MUIV_Window_LeftEdge_Right
        /* MUI 3.8 does not know this position */
        if (MUIMasterBase->lib_Version >= 20)
            leftEdge = MUIV_Window_LeftEdge_Right(8);
#endif
        // clang-format off
        controlWindowObject = WindowObject,
            MUIA_Window_Title, STRING_AGENT_CONTROL_TITLE,
            MUIA_Window_ID, MAKE_ID('A', 'G', 'C', 'W'),
            MUIA_HelpNode, "agent",
            MUIA_Window_CloseGadget, FALSE,
            MUIA_Window_SizeGadget, TRUE,
            MUIA_Window_DepthGadget, TRUE,
            MUIA_Window_DragBar, TRUE,
            MUIA_Window_NoMenus, TRUE,
            /* Opening must not take the focus from the window the agent
             * is working in */
            MUIA_Window_Activate, FALSE,
            MUIA_Window_LeftEdge, leftEdge,
            MUIA_Window_TopEdge, MUIV_Window_TopEdge_Delta(4),
            /* Wide enough for the title and a useful part of each step */
            MUIA_Window_Width, MUIV_Window_Width_Screen(25),
            WindowContents, VGroup,
                Child, TextObject,
                    MUIA_Text_PreParse, "\33c\33b",
                    MUIA_Text_Contents, STRING_AGENT_CONTROL_HEADING,
                End,
                Child, controlActivityText = TextObject,
                    MUIA_Frame, MUIV_Frame_Text,
                    MUIA_Background, MUII_TextBack,
                    MUIA_Text_SetMin, FALSE,
                    MUIA_Text_Contents, "",
                    MUIA_ShortHelp, STRING_AGENT_CONTROL_ACTIVITY_HELP,
                End,
                Child, HGroup,
                    Child, controlMessageString = StringObject,
                        MUIA_Frame, MUIV_Frame_String,
                        MUIA_CycleChain, TRUE,
                        MUIA_String_MaxLen, 1024,
                        MUIA_ShortHelp, STRING_AGENT_CONTROL_MESSAGE_HELP,
                    End,
                    Child, controlSendButton = makeButton(STRING_SEND, NULL, 0),
                End,
                Child, controlStopButton = makeButton(
                    STRING_STOP, STRING_AGENT_CONTROL_STOP_HELP, 100),
            End,
        End;
        // clang-format on
        if (controlWindowObject != NULL) {
            DoMethod(app, OM_ADDMEMBER, controlWindowObject);
            DoMethod(controlMessageString, MUIM_Notify,
                     MUIA_String_Acknowledge, MUIV_EveryTime,
                     controlMessageString, 2, MUIM_CallHook, &ControlSendHook);
            DoMethod(controlSendButton, MUIM_Notify, MUIA_Pressed, FALSE,
                     controlSendButton, 2, MUIM_CallHook, &ControlSendHook);
            DoMethod(controlStopButton, MUIM_Notify, MUIA_Pressed, FALSE,
                     controlStopButton, 2, MUIM_CallHook, &ControlStopHook);
        }
    }
    /* Without the window, begin falls back to iconifying the program */
    agentSetDesktopHooks(&hooks);
}
#endif /* DAEMON */
