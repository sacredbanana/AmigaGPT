#ifndef SETTINGS_WINDOW_H
#define SETTINGS_WINDOW_H

#include <exec/types.h>
#include <intuition/classusr.h>

/**
 * The tabs of the settings window, in the order they are shown
 **/
typedef enum {
    SETTINGS_PAGE_CHAT = 0,
    SETTINGS_PAGE_IMAGE,
    SETTINGS_PAGE_SPEECH,
    SETTINGS_PAGE_CONNECTION,
    SETTINGS_PAGE_AGENT,
    SETTINGS_PAGE_COUNT
} SettingsPage;

/**
 * Keep the tab that was showing when the window was last closed
 **/
#define SETTINGS_PAGE_LAST (-1)

/**
 * The settings window, or NULL before it is created (and always in the
 * daemon)
 **/
extern Object *settingsWindowObject;

/**
 * Create the settings window and add it to the application. Call it once
 * the main window exists.
 * @return RETURN_OK on success, RETURN_ERROR on failure
 **/
LONG createSettingsWindow(void);

/**
 * Open the settings window on a tab, or bring it to the front if it is
 * already open. Opening fills every tab from the stored settings.
 * @param page a SettingsPage, or SETTINGS_PAGE_LAST
 **/
void openSettingsWindow(LONG page);

#endif /* SETTINGS_WINDOW_H */
