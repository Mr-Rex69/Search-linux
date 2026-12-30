#include "shortcuts.h"

static void defaults(void) {
    ShortcutMap map;
    shortcuts_defaults(&map);
    for (int i = 0; i < CMD_COUNT; i++) {
        KeyBinding key = map.bindings[i];
        g_test_message("%s", shortcut_info[i].title);
        g_autofree char *error = shortcut_problem(&map, i, key);
        g_assert_null(error);
        g_assert_cmpint(shortcut_command(&map, key.key, key.mods), ==, i);
    }
    g_assert_cmpint(shortcut_command(&map, GDK_KEY_L, GDK_CONTROL_MASK | GDK_LOCK_MASK), ==, CMD_ADDRESS);
    g_assert_cmpint(shortcut_command(&map, GDK_KEY_braceright, GDK_CONTROL_MASK | GDK_SHIFT_MASK), ==, CMD_NEXT);
    g_assert_cmpint(shortcut_command(&map, GDK_KEY_a, 0), ==, CMD_NONE);
}

static void conflicts(void) {
    ShortcutMap map;
    shortcuts_defaults(&map);
    KeyBinding bad[] = {map.bindings[CMD_RELOAD], {GDK_KEY_a, 0}, {GDK_KEY_m, GDK_SHIFT_MASK},
        {GDK_KEY_4, GDK_CONTROL_MASK}, {GDK_KEY_Tab, GDK_CONTROL_MASK}, {GDK_KEY_F5, 0},
        {GDK_KEY_c, GDK_CONTROL_MASK}, {GDK_KEY_plus, GDK_CONTROL_MASK}};
    for (guint i = 0; i < G_N_ELEMENTS(bad); i++) {
        g_autofree char *error = shortcut_problem(&map, CMD_ADDRESS, bad[i]);
        g_assert_nonnull(error);
    }
}

static void persist(void) {
    ShortcutMap map, loaded;
    g_autoptr(GKeyFile) state = g_key_file_new();
    shortcuts_defaults(&map);
    KeyBinding first = map.bindings[CMD_SEARCH_TABS];
    map.bindings[CMD_SEARCH_TABS] = map.bindings[CMD_ADDRESS];
    map.bindings[CMD_ADDRESS] = first;
    shortcuts_save(&map, state);
    g_assert_false(g_key_file_has_key(state, "shortcuts", "new-tab", NULL));
    shortcuts_load(&loaded, state);
    g_assert_cmpint(shortcut_command(&loaded, GDK_KEY_k, GDK_CONTROL_MASK), ==, CMD_ADDRESS);
    g_assert_cmpint(shortcut_command(&loaded, GDK_KEY_l, GDK_CONTROL_MASK), ==, CMD_SEARCH_TABS);
    g_key_file_set_string(state, "shortcuts", "focus-address", "invalid");
    shortcuts_load(&loaded, state);
    g_assert_cmpint(shortcut_command(&loaded, GDK_KEY_l, GDK_CONTROL_MASK), ==, CMD_ADDRESS);
    g_assert_cmpint(shortcut_command(&loaded, GDK_KEY_k, GDK_CONTROL_MASK), ==, CMD_SEARCH_TABS);
}

int main(int argc, char **argv) {
    g_test_init(&argc, &argv, NULL);
    g_test_add_func("/shortcuts/defaults", defaults);
    g_test_add_func("/shortcuts/conflict", conflicts);
    g_test_add_func("/shortcuts/persist", persist);
    return g_test_run();
}
