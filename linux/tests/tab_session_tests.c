#include "tab_session.h"

static void restore_pins(void) {
    g_autoptr(GKeyFile) state = g_key_file_new();
    const char *data = "[session]\ntabs=a;b;c;d;e;\npinned=false;true;false;true;true;\n"
                       "groups=one;two;;four;;\nactive=3\n";
    g_assert_true(g_key_file_load_from_data(state, data, -1, G_KEY_FILE_NONE, NULL));
    guint active;
    g_autoptr(GPtrArray) tabs = tab_session_read(state, &active);
    g_assert_cmpuint(tabs->len, ==, 5);
    const char *uris[] = {"b", "d", "e", "a", "c"};
    const char *groups[] = {"two", "four", NULL, "one", NULL};
    for (guint i = 0; i < tabs->len; i++) {
        SessionTab *tab = g_ptr_array_index(tabs, i);
        g_assert_cmpstr(tab->uri, ==, uris[i]);
        g_assert_cmpstr(tab->group, ==, groups[i]);
        g_assert_cmpint(tab->pinned, ==, i < 3);
    }
    g_assert_cmpuint(active, ==, 1);
}

static void restore_short_lists(void) {
    g_autoptr(GKeyFile) state = g_key_file_new();
    const char *data = "[session]\ntabs=a;b;;\npinned=true;true;\ngroups=first;\nactive=99\n";
    g_assert_true(g_key_file_load_from_data(state, data, -1, G_KEY_FILE_NONE, NULL));
    guint active;
    g_autoptr(GPtrArray) tabs = tab_session_read(state, &active);
    g_assert_cmpuint(tabs->len, ==, 3);
    g_assert_cmpuint(active, ==, 0);
    SessionTab *second = g_ptr_array_index(tabs, 1);
    g_assert_true(second->pinned);
    g_assert_null(second->group);
    SessionTab *last = g_ptr_array_index(tabs, 2);
    g_assert_false(last->pinned);
    g_assert_cmpstr(last->uri, ==, "about:blank");
}

static void restore_empty(void) {
    g_autoptr(GKeyFile) state = g_key_file_new();
    guint active;
    g_autoptr(GPtrArray) tabs = tab_session_read(state, &active);
    g_assert_cmpuint(tabs->len, ==, 0);
    g_assert_cmpuint(active, ==, 0);
}

int main(int argc, char **argv) {
    g_test_init(&argc, &argv, NULL);
    g_test_add_func("/session/pins-and-selection", restore_pins);
    g_test_add_func("/session/short-lists", restore_short_lists);
    g_test_add_func("/session/empty", restore_empty);
    return g_test_run();
}
