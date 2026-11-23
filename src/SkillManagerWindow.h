#ifndef SKILL_MANAGER_WINDOW_H
#define SKILL_MANAGER_WINDOW_H

#include <exec/types.h>

/**
 * The Skills window of the Agent tab: lists the skills the active project
 * can use and lets the user import, edit and delete them. Built-in skills
 * are listed but cannot be edited or deleted. GUI build only.
 **/

/**
 * Create the window. Call once the application object exists.
 **/
void createSkillManagerWindow(void);

/**
 * Open the window, showing the skills as they are now
 **/
void openSkillManagerWindow(void);

/**
 * Look for skills again and show them, if the window is open. Call after
 * anything that may have added, changed or removed a skill, or switched
 * the project.
 **/
void refreshSkillManagerWindow(void);

#endif /* SKILL_MANAGER_WINDOW_H */
