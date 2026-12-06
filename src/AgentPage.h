#ifndef AGENT_PAGE_H
#define AGENT_PAGE_H

#include <exec/types.h>
#include <intuition/classusr.h>
#include <intuition/screens.h>

/**
 * The Agent tab of the main window. GUI build only.
 **/

/**
 * Build the contents of the Agent tab
 * @return the group to add to the tab register, or NULL on failure
 **/
Object *createAgentPage(void);

/**
 * Connect the gadgets of the Agent tab. Call once the main window exists.
 **/
void addAgentPageActions(void);

/**
 * The prompt editor of the Agent tab
 **/
Object *agentPagePromptEditor(void);

/**
 * The view showing the agent's conversation, for the Edit menu
 **/
Object *agentPageTranscriptView(void);

/**
 * Show the saved session and colour the buttons. Call once the main window
 * is open and the pens are allocated.
 **/
void agentPageWindowOpened(void);

/**
 * Colour New and Delete the same way as the other tabs. Call after the
 * screen pens are allocated, and again when the screen changes.
 **/
void agentPageColorButtons(void);

/**
 * Open a text file for editing in the agent's editor window. Saving writes
 * it back.
 * @param path the file in the local character set
 **/
void agentPageOpenEditor(CONST_STRPTR path);

/**
 * Lock or unlock the Agent tab while a request is running
 **/
void agentPageSetBusy(BOOL busy);

/**
 * Open the agent's instructions (AGENTS.md) or its MCP server list in the
 * editor window
 **/
void agentPageEditInstructions(void);
void agentPageEditMcp(void);

/**
 * Whether the editor window exists (it does not on AROS)
 **/
BOOL agentPageCanEdit(void);

/**
 * Free what the Agent tab holds
 **/
void freeAgentPage(void);

#endif /* AGENT_PAGE_H */
