#include <proto/dos.h>

enum MenuItemID {
    MENU_ITEM_NULL = 0L,
    MENU_ITEM_PROJECT,
    MENU_ITEM_PROJECT_PRINT,
    MENU_ITEM_PROJECT_SETTINGS,
    MENU_ITEM_PROJECT_ABOUT_AMIGAGPT,
    MENU_ITEM_PROJECT_ABOUT_MUI,
    MENU_ITEM_PROJECT_QUIT,
    MENU_ITEM_EDIT,
    MENU_ITEM_EDIT_CUT,
    MENU_ITEM_EDIT_COPY,
    MENU_ITEM_EDIT_PASTE,
    MENU_ITEM_EDIT_CLEAR,
    MENU_ITEM_EDIT_SELECT_ALL,
    MENU_ITEM_VIEW,
    MENU_ITEM_VIEW_MUI_SETTINGS,
    MENU_ITEM_VIEW_CLEAR_MUI_SETTINGS,
    MENU_ITEM_SPEECH,
    MENU_ITEM_SPEECH_ENABLED,
    MENU_ITEM_AREXX,
    MENU_ITEM_AREXX_AREXX_SHELL,
    MENU_ITEM_AREXX_IMPORT_SCRIPT,
    MENU_ITEM_AREXX_RUN_SCRIPT,
    MENU_ITEM_AREXX_SCRIPT,
    MENU_ITEM_HELP,
    MENU_ITEM_HELP_OPEN_DOCUMENTATION
};

extern Object *menuStrip;

void createMenu();

void addMenuActions();

/**
 * @brief Enable or disable the Edit menu items depending on whether one of the
 * input text editors currently holds the keyboard focus
 */
void updateEditMenuItemsEnabled();
