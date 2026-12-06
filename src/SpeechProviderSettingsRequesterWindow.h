#ifndef SPEECH_PROVIDER_SETTINGS_REQUESTER_WINDOW_H
#define SPEECH_PROVIDER_SETTINGS_REQUESTER_WINDOW_H

#include <libraries/mui.h>

/**
 * Create the Speech page of the settings window
 * @return the page group, or NULL on failure
 **/
Object *createSpeechSettingsPage(void);

/**
 * Fill the Speech page from the stored settings, throwing away unsaved
 * changes
 **/
void loadSpeechSettingsPage(void);

/**
 * Store what the Speech page shows and restart speech with it
 * @return FALSE, leaving the page as it is, if a field is not valid
 **/
BOOL commitSpeechSettingsPage(void);

CONST_STRPTR speechLookupXAIVoiceName(CONST_STRPTR voiceId);

#endif
