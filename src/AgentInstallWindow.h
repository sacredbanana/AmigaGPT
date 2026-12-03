#ifndef AGENT_INSTALL_WINDOW_H
#define AGENT_INSTALL_WINDOW_H

#include <exec/types.h>

/**
 * The Downloads and installing window of the Agent tab: the drawer the
 * agent saves downloads in, the drawer it installs programs in, and whether
 * the user or the agent goes through a package's installer. GUI build only.
 **/

/**
 * Create the window. Call once the application object exists.
 **/
void createAgentInstallWindow(void);

/**
 * Open the window, showing the settings as they are now
 **/
void openAgentInstallWindow(void);

/**
 * Store the drawers typed into the window, if they changed. Call before the
 * agent starts a turn, so a drawer picked but not yet confirmed is used.
 **/
void commitAgentInstallWindow(void);

#endif /* AGENT_INSTALL_WINDOW_H */
