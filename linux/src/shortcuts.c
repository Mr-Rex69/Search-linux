#include "shortcuts.h"

const ShortcutInfo shortcut_info[CMD_COUNT] = {
    [CMD_ADDRESS] = {"focus-address", "Search or enter address", "<Control>l"},
    [CMD_SEARCH_TABS] = {"search-tabs", "Search open tabs", "<Control>k"},
    [CMD_NEW_TAB] = {"new-tab", "New tab", "<Control>t"},
    [CMD_CLOSE_TAB] = {"close-tab", "Close tab", "<Control>w"},
    [CMD_PASTE_GO] = {"paste-go", "Paste and go", "<Control><Shift>v"},
    [CMD_PRIVATE] = {"private-tab", "New private tab", "<Control><Shift>n"},
    [CMD_REOPEN] = {"reopen-tab", "Reopen closed tab", "<Control><Shift>t"},
    [CMD_DUPLICATE] = {"duplicate", "Duplicate tab", "<Control>d"},
    [CMD_PIN] = {"pin-tab", "Pin or unpin tab", "<Control><Alt>p"},
    [CMD_MUTE] = {"mute-tab", "Mute or unmute tab", "<Control><Shift>m"},
    [CMD_NEXT] = {"next-tab", "Next tab", "<Control><Shift>bracketright"},
    [CMD_PREVIOUS] = {"previous-tab", "Previous tab", "<Control><Shift>bracketleft"},
    [CMD_SPLIT] = {"split", "Toggle split view", "<Control><Alt>n"},
    [CMD_SPLIT_ADD] = {"add-split", "Add page to split view", "<Control><Alt><Shift>n"},
    [CMD_PANE_LEFT] = {"pane-left", "Previous split pane", "<Control><Alt>Left"},
    [CMD_PANE_RIGHT] = {"pane-right", "Next split pane", "<Control><Alt>Right"},
    [CMD_BACK] = {"back", "Go back", "<Alt>Left"},
    [CMD_FORWARD] = {"forward", "Go forward", "<Alt>Right"},
    [CMD_RELOAD] = {"reload", "Reload", "<Control>r"},
    [CMD_RELOAD_FRESH] = {"reload-fresh", "Reload without cache", "<Control><Alt>r"},
    [CMD_HOME] = {"home", "Go to homepage", "<Alt>Home"},
    [CMD_FIND] = {"find", "Find in page", "<Control>f"},
    [CMD_FIND_NEXT] = {"find-next", "Find next", "<Control>g"},
    [CMD_FIND_PREVIOUS] = {"find-previous", "Find previous", "<Control><Shift>g"},
    [CMD_COPY_ADDRESS] = {"copy-address", "Copy page address", "<Control><Shift>c"},
    [CMD_SITE] = {"site", "Site controls", "<Control>i"},
    [CMD_PRINT] = {"print", "Print page", "<Control>p"},
    [CMD_BOOKMARK] = {"add-bookmark", "Bookmark page", "<Control><Shift>b"},
    [CMD_BOOKMARKS] = {"bookmarks", "Show bookmarks", "<Control><Shift>o"},
    [CMD_HISTORY] = {"history", "Show history", "<Control>y"},
    [CMD_DOWNLOADS] = {"downloads", "Show downloads", "<Control><Shift>j"},
    [CMD_SIDEBAR] = {"sidebar", "Show or hide tab controls", "<Control>s"},
    [CMD_LAYOUT] = {"layout", "Change tab layout", "<Control><Shift>s"},
    [CMD_READER] = {"reader", "Reader mode", "<Control><Shift>r"},
    [CMD_PIP] = {"pip", "Picture in picture", "<Control><Shift>p"},
    [CMD_HIDE_ELEMENT] = {"hide-element", "Hide an element", "<Control><Shift>h"},
    [CMD_HIDDEN] = {"hidden-elements", "Review hidden elements", "<Control><Shift>u"},
    [CMD_PASSWORDS] = {"passwords", "Passwords", "<Control><Alt>l"},
    [CMD_SETTINGS] = {"settings", "Settings", "<Control>comma"},
    [CMD_FULLSCREEN] = {"fullscreen", "Enter or leave fullscreen", "F11"},
    [CMD_NEW_WINDOW] = {"new-window", "New window", "<Control>n"},
    [CMD_CLOSE_WINDOW] = {"close-window", "Close window", "<Control><Shift>w"},
    [CMD_QUIT] = {"quit", "Quit Search", "<Control>q"}
};

KeyBinding shortcut_binding(guint key, GdkModifierType state) {
    GdkModifierType mods = state & gtk_accelerator_get_default_mod_mask();
    if (key == GDK_KEY_braceleft) key = GDK_KEY_bracketleft;
    if (key == GDK_KEY_braceright) key = GDK_KEY_bracketright;
    return (KeyBinding){gdk_keyval_to_lower(key), mods};
}

static gboolean same(KeyBinding a, KeyBinding b) {
    return a.key == b.key && a.mods == b.mods;
}

static KeyBinding parse(const char *name) {
    guint key;
    GdkModifierType mods;
    if (!name || !gtk_accelerator_parse(name, &key, &mods)) return (KeyBinding){0};
    return shortcut_binding(key, mods);
}

void shortcuts_defaults(ShortcutMap *map) {
    for (guint i = 0; i < CMD_COUNT; i++)
        map->bindings[i] = parse(shortcut_info[i].default_binding);
}

static gboolean reserved(KeyBinding binding) {
    guint key = binding.key;
    GdkModifierType mods = binding.mods;
    if (key == GDK_KEY_Tab || key == GDK_KEY_ISO_Left_Tab ||
        key == GDK_KEY_Escape || key == GDK_KEY_F5) return TRUE;
    if (key >= GDK_KEY_1 && key <= GDK_KEY_9 &&
        (mods == GDK_CONTROL_MASK || mods == (GDK_CONTROL_MASK | GDK_ALT_MASK))) return TRUE;
    if (mods == GDK_CONTROL_MASK) {
        switch (key) {
        case GDK_KEY_Page_Up: case GDK_KEY_Page_Down:
        case GDK_KEY_bracketleft: case GDK_KEY_bracketright:
        case GDK_KEY_c: case GDK_KEY_x: case GDK_KEY_v: case GDK_KEY_z: case GDK_KEY_a:
            return TRUE;
        default: break;
        }
    }
    if (mods == GDK_CONTROL_MASK || mods == (GDK_CONTROL_MASK | GDK_SHIFT_MASK)) {
        switch (key) {
        case GDK_KEY_plus: case GDK_KEY_equal: case GDK_KEY_KP_Add:
        case GDK_KEY_minus: case GDK_KEY_KP_Subtract: case GDK_KEY_0: case GDK_KEY_KP_0:
            return TRUE;
        default: break;
        }
    }
    return FALSE;
}

char *shortcut_problem(const ShortcutMap *map, BrowserCommand command, KeyBinding binding) {
    if (!binding.key || !gtk_accelerator_valid(binding.key, binding.mods) ||
        (!(binding.mods & (GDK_CONTROL_MASK | GDK_ALT_MASK | GDK_SUPER_MASK | GDK_META_MASK)) &&
         !(binding.key >= GDK_KEY_F1 && binding.key <= GDK_KEY_F35)))
        return g_strdup("Use Ctrl, Alt or Super with a key, or use a function key.");
    if (reserved(binding)) return g_strdup("This shortcut is reserved for navigation or editing.");
    for (int i = 0; i < CMD_COUNT; i++) {
        if (i != command && same(map->bindings[i], binding))
            return g_strdup_printf("This shortcut is already used for “%s”.", shortcut_info[i].title);
    }
    return NULL;
}

void shortcuts_load(ShortcutMap *map, GKeyFile *state) {
    shortcuts_defaults(map);
    gboolean overridden[CMD_COUNT] = {0};
    for (int i = 0; i < CMD_COUNT; i++) {
        g_autofree char *name = g_key_file_get_string(state, "shortcuts", shortcut_info[i].key, NULL);
        if (!name) continue;
        KeyBinding binding = parse(name);
        if (!same(binding, map->bindings[i])) {
            map->bindings[i] = binding;
            overridden[i] = TRUE;
        }
    }
    /* Validate as a set so exchanged bindings survive a restart. A damaged
     * preference falls back to its default, including cascading conflicts. */
    gboolean changed;
    do {
        changed = FALSE;
        for (int i = 0; i < CMD_COUNT; i++) {
            if (!overridden[i]) continue;
            g_autofree char *reason = shortcut_problem(map, i, map->bindings[i]);
            if (reason) {
                map->bindings[i] = parse(shortcut_info[i].default_binding);
                overridden[i] = FALSE;
                changed = TRUE;
            }
        }
    } while (changed);
}

void shortcuts_save(const ShortcutMap *map, GKeyFile *state) {
    for (guint i = 0; i < CMD_COUNT; i++) {
        KeyBinding binding = map->bindings[i];
        if (same(binding, parse(shortcut_info[i].default_binding))) {
            g_key_file_remove_key(state, "shortcuts", shortcut_info[i].key, NULL);
        } else {
            g_autofree char *name = gtk_accelerator_name(binding.key, binding.mods);
            g_key_file_set_string(state, "shortcuts", shortcut_info[i].key, name);
        }
    }
}

BrowserCommand shortcut_command(const ShortcutMap *map, guint key, GdkModifierType state) {
    KeyBinding actual = shortcut_binding(key, state);
    for (int i = 0; i < CMD_COUNT; i++)
        if (same(actual, map->bindings[i])) return i;
    return CMD_NONE;
}

char *shortcut_label(const ShortcutMap *map, BrowserCommand command) {
    KeyBinding binding = map->bindings[command];
    return gtk_accelerator_get_label(binding.key, binding.mods);
}
