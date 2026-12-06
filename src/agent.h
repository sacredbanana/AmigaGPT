#ifndef AGENT_H
#define AGENT_H

#include <exec/types.h>
#include "openai.h"
#include "AmigaGPTConfig.h"

struct json_object;
struct Window;

/**
 * Agent mode: the model works towards a goal by calling tools (AmigaDOS
 * shell, files, ARexx, skills, subagents and MCP servers) in a loop until it
 * has an answer. Everything the agent stores lives as plain files so it can
 * be read and edited with any text editor:
 *
 *   AMIGAGPT:agent/settings.json    approval mode, effort, model, projects,
 *                                   download and install drawers
 *   AMIGAGPT:agent/sessions.json    the saved sessions: id, title, project
 *   AMIGAGPT:agent/sessions/<id>.json  the history of one session
 *   AMIGAGPT:agent/AGENTS.md        instructions for every project
 *   AMIGAGPT:agent/mcp.json         MCP servers for every project
 *   AMIGAGPT:agent/skills/<name>/SKILL.md
 *   AMIGAGPT:agent/commands/<name>.md
 *   AMIGAGPT:agent/agents/<name>.md
 *
 * A project is a drawer. It may hold its own AGENTS.md, and .agents/skills,
 * .agents/commands, .agents/agents and .agents/mcp.json (.claude/ is read
 * too), which are added to the global ones while the project is active.
 **/
#define AGENT_DIR "AMIGAGPT:agent"
#define AGENT_SETTINGS_PATH AGENT_DIR "/settings.json"
/* The single session file of older versions, moved into the session list */
#define AGENT_OLD_SESSION_PATH AGENT_DIR "/session.json"
#define AGENT_SESSION_INDEX_PATH AGENT_DIR "/sessions.json"
#define AGENT_SESSIONS_DIR AGENT_DIR "/sessions"
#define AGENT_GLOBAL_INSTRUCTIONS_PATH AGENT_DIR "/AGENTS.md"
#define AGENT_GLOBAL_MCP_PATH AGENT_DIR "/mcp.json"
#define AGENT_GLOBAL_SKILLS_DIR AGENT_DIR "/skills"
#define AGENT_GLOBAL_COMMANDS_DIR AGENT_DIR "/commands"
#define AGENT_GLOBAL_AGENTS_DIR AGENT_DIR "/agents"

#define AGENT_PATH_LENGTH 512
#define AGENT_TOOL_OUTPUT_MAX 16000

/**
 * How much the agent may do without asking
 **/
typedef enum {
    /* Reading is free. Shell, ARexx, MCP and file changes ask first */
    AGENT_APPROVAL_ASK = 0,
    /* Nothing that changes the system is allowed to run */
    AGENT_APPROVAL_READ_ONLY,
    /* File writes and edits are allowed. Shell, ARexx and MCP ask first */
    AGENT_APPROVAL_ACCEPT_EDITS,
    /* Everything runs without asking */
    AGENT_APPROVAL_FULL_AUTO,
    AGENT_APPROVAL_COUNT
} AgentApprovalMode;

/**
 * Reasoning effort requested from the model. Default sends nothing and
 * leaves the choice to the provider
 **/
typedef enum {
    AGENT_EFFORT_DEFAULT = 0,
    AGENT_EFFORT_LOW,
    AGENT_EFFORT_MEDIUM,
    AGENT_EFFORT_HIGH,
    AGENT_EFFORT_COUNT
} AgentEffort;

/**
 * What a piece of transcript text is, so it can be shown in its own style
 **/
typedef enum {
    /* Plain text, such as the answer to a slash command. It may arrive in
     * pieces and carries its own line breaks. */
    AGENT_OUTPUT_INFO = 0,
    /* Each of the others is one whole block without a final line break */
    AGENT_OUTPUT_USER,      /* what the user asked */
    AGENT_OUTPUT_REASONING, /* the model's reasoning, as far as it shows it */
    AGENT_OUTPUT_REPLY,     /* the model's answer, which may use Markdown */
    AGENT_OUTPUT_TOOL,      /* a tool call, as "> name detail" */
    AGENT_OUTPUT_ERROR      /* a failed request or a stop */
} AgentOutputKind;

/**
 * Receives text for the transcript as the agent produces it
 * @param kind what the text is
 * @param text UTF-8 text
 **/
typedef void (*AgentOutputFunc)(AgentOutputKind kind, CONST_STRPTR text);

/** Convert UTF-8 to the local character set. Free it with FreeVec() */
STRPTR agentToLocal(CONST_STRPTR utf8);

/** Convert the local character set to UTF-8. Free it with FreeVec() */
STRPTR agentToUtf8(CONST_STRPTR local);

/**
 * Create the agent drawers, load the settings and the saved session
 * @return RETURN_OK on success, RETURN_ERROR on failure
 **/
LONG agentInit(void);

/**
 * Save the session and free everything the agent holds
 **/
void agentShutdown(void);

/**
 * The window requesters open over, or NULL for none
 **/
void agentSetRequesterWindow(APTR windowObject);

/**
 * What agentDesktopHooks.beforeInput tells the agent
 **/
typedef enum {
    AGENT_INPUT_GO = 0,  /* go ahead */
    AGENT_INPUT_STOPPED, /* the user stopped the agent */
    AGENT_INPUT_NO_FOCUS /* keys would reach the control window: no other
                            window has the input focus */
} AgentInputState;

/**
 * How the program steps aside while the agent looks at and operates the
 * desktop, and lets the user follow, talk to and stop it. Any member may be
 * NULL.
 **/
struct AgentDesktopHooks {
    /* Desktop control starts: put the program's windows away and show the
     * control window */
    void (*begin)(void);
    /* Desktop control ends: close the control window and bring the
     * program's windows back */
    void (*end)(void);
    /* What the agent is doing now, in UTF-8 */
    void (*activity)(CONST_STRPTR text);
    /* Before the agent clicks (keyboard FALSE) or types (TRUE). It waits
     * while the user is writing a message in the control window */
    AgentInputState (*beforeInput)(BOOL keyboard);
    /* After the agent clicked or typed */
    void (*afterInput)(void);
    /* The control window, which the agent keeps clear of, or NULL */
    struct Window *(*controlWindow)(void);
    /* A message the user wrote while the agent was working, in UTF-8, or
     * NULL. Free it with FreeVec() */
    STRPTR (*takeMessage)(void);
};

/**
 * Set the desktop hooks. NULL removes them. The structure is copied.
 **/
void agentSetDesktopHooks(const struct AgentDesktopHooks *hooks);

AgentApprovalMode agentGetApprovalMode(void);
void agentSetApprovalMode(AgentApprovalMode mode);
AgentEffort agentGetEffort(void);
void agentSetEffort(AgentEffort effort);

/**
 * The model the agent uses. An empty string means the chat model of the
 * active chat profile
 **/
CONST_STRPTR agentGetModel(void);
void agentSetModel(CONST_STRPTR model);

/**
 * The model a request would use right now
 **/
CONST_STRPTR agentEffectiveModel(void);

/**
 * How a package's installer (an Install icon run by Installer, or an
 * install program) is gone through. The agent always installs a package
 * that has an installer with it, never by copying its files itself.
 **/
typedef enum {
    /* The agent opens the installer and waits while the user goes through
     * it */
    AGENT_INSTALLER_USER = 0,
    /* The agent goes through the installer itself with the mouse and
     * keyboard */
    AGENT_INSTALLER_AGENT,
    AGENT_INSTALLER_COUNT
} AgentInstallerMode;

AgentInstallerMode agentGetInstallerMode(void);
void agentSetInstallerMode(AgentInstallerMode mode);

/**
 * Whether the agent prefers the host computer's programs to the ones
 * installed on the Amiga, when the Amiga is emulated and the Host-Tools
 * commands are installed (AmiKit, Amiberry). On by default; it changes
 * nothing when there are no host tools.
 **/
BOOL agentGetPreferHostTools(void);
void agentSetPreferHostTools(BOOL prefer);

/**
 * Whether this Amiga is emulated and has working Host-Tools commands, so
 * the preference above means anything. Checked once, then remembered.
 **/
BOOL agentHostToolsAvailable(void);

/**
 * The drawer the agent saves downloads in, in the local character set. An
 * empty string means the project drawer, or RAM: with no project.
 **/
CONST_STRPTR agentGetDownloadDrawer(void);
void agentSetDownloadDrawer(CONST_STRPTR drawer);

/**
 * The drawer the agent installs programs in, each in a drawer of its own,
 * in the local character set. Commands that must be in the command path go
 * to C: instead. An empty string means wherever the installer suggests.
 **/
CONST_STRPTR agentGetInstallDrawer(void);
void agentSetInstallDrawer(CONST_STRPTR drawer);

ULONG agentProjectCount(void);
CONST_STRPTR agentProjectName(ULONG index);
CONST_STRPTR agentProjectPath(ULONG index);

/**
 * @return the index of the active project or -1 when there is none
 **/
LONG agentGetActiveProject(void);

/**
 * A session belongs to one project, so switching to another project while
 * the current session has a history starts a new session
 **/
void agentSetActiveProject(LONG index);

/**
 * Add a drawer as a project and make it the active one
 * @param path the drawer in the local character set
 * @return the index of the project or -1 on failure
 **/
LONG agentAddProject(CONST_STRPTR path);
void agentRemoveProject(ULONG index);

/**
 * The instructions file of the active project, or the global one when no
 * project is active. The file is created empty if it does not exist.
 * @param buffer receives the path
 **/
void agentInstructionsPath(STRPTR buffer, ULONG size);

/**
 * The MCP server file of the active project, or the global one when no
 * project is active. A file with an empty server list is created if it does
 * not exist.
 * @param buffer receives the path
 **/
void agentMcpConfigPath(STRPTR buffer, ULONG size);

/**
 * Copy a skill into the global skills drawer
 * @param source a drawer holding SKILL.md, a SKILL.md file, or an http(s)
 * URL of a SKILL.md file, in the local character set
 * @param nameOut receives the name of the skill
 * @return TRUE if the skill was imported
 **/
BOOL agentImportSkill(CONST_STRPTR source, STRPTR nameOut, ULONG nameSize);

/**
 * Where a skill comes from
 **/
typedef enum {
    /* Part of the program. It cannot be edited or deleted */
    AGENT_SKILL_BUILT_IN = 0,
    /* AMIGAGPT:agent/skills, for every project */
    AGENT_SKILL_GLOBAL,
    /* The .agents/skills (or .claude/skills) drawer of the active project */
    AGENT_SKILL_PROJECT
} AgentSkillScope;

/**
 * Look for skills again, for the active project. The agent does this
 * itself before each task and after it writes a SKILL.md file.
 **/
void agentReloadSkills(void);

/** The number of skills found by the last look */
ULONG agentSkillCount(void);

/** The name of a skill in UTF-8 */
CONST_STRPTR agentSkillName(ULONG index);

/** The description of a skill in UTF-8 */
CONST_STRPTR agentSkillDescription(ULONG index);

/** The SKILL.md file of a skill in the local character set, or "" for a
 * built-in skill */
CONST_STRPTR agentSkillFile(ULONG index);

AgentSkillScope agentSkillScope(ULONG index);

/**
 * Delete the drawer of a skill and everything in it. Built-in skills cannot
 * be deleted, and nothing is deleted while the agent is working.
 * @return TRUE if it was deleted
 **/
BOOL agentDeleteSkill(ULONG index);

/**
 * Start a new, empty session. The current one stays in the session list.
 * The new session is saved once it has its first prompt.
 **/
void agentNewSession(void);

/**
 * Sessions are kept newest first. Each belongs to the project that was
 * active when it last ran, or to no project.
 **/
ULONG agentSessionCount(void);

/** The title of a session in UTF-8 */
CONST_STRPTR agentSessionTitle(ULONG index);

/** The drawer of the project a session belongs to, or "" for none */
CONST_STRPTR agentSessionProjectPath(ULONG index);

/**
 * @return the index of the current session, or -1 while it is new and has
 * not been saved yet
 **/
LONG agentCurrentSession(void);

/**
 * Make a saved session the current one and activate its project
 * @return TRUE if it was loaded
 **/
BOOL agentLoadSession(ULONG index);

/**
 * Delete a saved session. Deleting the current one starts a new session.
 **/
void agentDeleteSession(ULONG index);

/**
 * A number that changes whenever another session becomes the current one,
 * so a front end knows to show its transcript again
 **/
ULONG agentSessionSerial(void);

/**
 * Write the user and assistant text of the current session to output
 **/
void agentRenderSession(AgentOutputFunc output);

/**
 * Run one user turn: a slash command, or a prompt the agent works on until
 * it has an answer or is cancelled.
 * @param prompt the prompt in UTF-8
 * @param output receives transcript text
 * @return TRUE if the turn finished normally
 **/
BOOL agentRun(CONST_STRPTR prompt, AgentOutputFunc output);

#endif /* AGENT_H */
