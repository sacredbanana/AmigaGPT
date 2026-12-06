#ifndef CUSTOM_SERVER_SETTINGS_REQUESTER_WINDOW_H
#define CUSTOM_SERVER_SETTINGS_REQUESTER_WINDOW_H

#include <proto/dos.h>
#include <libraries/mui.h>

/**
 * Create the Chat and Image pages of the settings window. Each holds its own
 * profile list and form.
 * @return the page group, or NULL on failure
 **/
Object *createChatProviderSettingsPage(void);
Object *createImageProviderSettingsPage(void);

/**
 * Fill a page from the stored settings, throwing away unsaved changes
 **/
void loadChatProviderSettingsPage(void);
void loadImageProviderSettingsPage(void);

/**
 * Store what a page shows
 * @return FALSE, leaving the page as it is, if a field is not valid
 **/
BOOL commitChatProviderSettingsPage(void);
BOOL commitImageProviderSettingsPage(void);

/**
 * Tell the pages which of them is showing. The gadget hooks act on that one.
 **/
void showProviderSettingsPage(BOOL isImageMode);

#endif
