#ifndef AGENT_CONTROL_WINDOW_H
#define AGENT_CONTROL_WINDOW_H

#include <exec/types.h>

/**
 * The small window shown while the agent operates the desktop. It tells the
 * user that the agent is in control, shows what it is doing, lets the user
 * write to it and stop it. GUI build only.
 **/

/**
 * Create the window and hand its hooks to the agent. Call once the
 * application object exists.
 **/
void createAgentControlWindow(void);

#endif /* AGENT_CONTROL_WINDOW_H */
