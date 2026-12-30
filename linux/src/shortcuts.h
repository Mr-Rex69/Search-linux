#pragma once

#include <gtk/gtk.h>

typedef enum {
    CMD_ADDRESS, CMD_SEARCH_TABS, CMD_NEW_TAB, CMD_CLOSE_TAB,
    CMD_PASTE_GO, CMD_PRIVATE, CMD_REOPEN, CMD_DUPLICATE, CMD_PIN, CMD_MUTE,
    CMD_NEXT, CMD_PREVIOUS, CMD_SPLIT, CMD_SPLIT_ADD, CMD_PANE_LEFT, CMD_PANE_RIGHT,
    CMD_BACK, CMD_FORWARD, CMD_RELOAD, CMD_RELOAD_FRESH, CMD_HOME,
    CMD_FIND, CMD_FIND_NEXT, CMD_FIND_PREVIOUS, CMD_COPY_ADDRESS, CMD_SITE,
    CMD_PRINT, CMD_BOOKMARK, CMD_BOOKMARKS, CMD_HISTORY, CMD_DOWNLOADS,
    CMD_SIDEBAR, CMD_LAYOUT, CMD_READER, CMD_PIP, CMD_HIDE_ELEMENT, CMD_HIDDEN,
    CMD_PASSWORDS, CMD_SETTINGS, CMD_FULLSCREEN, CMD_NEW_WINDOW, CMD_CLOSE_WINDOW, CMD_QUIT,
    CMD_COUNT,
    CMD_NONE = -1
} BrowserCommand;

typedef struct {
    const char *key;
    const char *title;
    const char *default_binding;
} ShortcutInfo;

typedef struct {
    guint key;
    GdkModifierType mods;
} KeyBinding;

typedef struct {
    KeyBinding bindings[CMD_COUNT];
} ShortcutMap;

extern const ShortcutInfo shortcut_info[CMD_COUNT];

void shortcuts_defaults(ShortcutMap *map);
void shortcuts_load(ShortcutMap *map, GKeyFile *state);
void shortcuts_save(const ShortcutMap *map, GKeyFile *state);
KeyBinding shortcut_binding(guint key, GdkModifierType state);
BrowserCommand shortcut_command(const ShortcutMap *map, guint key, GdkModifierType state);
char *shortcut_problem(const ShortcutMap *map, BrowserCommand command, KeyBinding binding);
char *shortcut_label(const ShortcutMap *map, BrowserCommand command);
