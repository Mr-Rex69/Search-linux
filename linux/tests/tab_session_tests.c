#include "tab_session.h"
#include <string.h>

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

static void save_excludes_private(void) {
    g_autoptr(GKeyFile) state = g_key_file_new();
    g_autoptr(GPtrArray) tabs = g_ptr_array_new_with_free_func(session_tab_free);
    SessionTab *first = session_tab_new("https://first.example/a;b", FALSE);
    first->title = g_strdup("Test; a\nb");
    first->group = g_strdup("Research");
    first->space_id = g_strdup("work");
    first->last_used = 42;
    first->keep_awake = TRUE;
    SessionTab *secret = session_tab_new("https://secret.example/", TRUE);
    secret->title = g_strdup("secret tab");
    secret->pinned = TRUE;
    secret->space_id = g_strdup("secret-space");
    SessionTab *last = session_tab_new("https://last.example", FALSE);
    last->pinned = TRUE;
    g_ptr_array_add(tabs, first);
    g_ptr_array_add(tabs, secret);
    g_ptr_array_add(tabs, last);
    tab_session_write(state, tabs, 1);
    g_autofree char *encoded = g_key_file_to_data(state, NULL, NULL);
    g_assert_null(strstr(encoded, "secret"));
    guint active;
    g_autoptr(GPtrArray) restored = tab_session_read(state, &active);
    g_assert_cmpuint(restored->len, ==, 2);
    g_assert_cmpuint(active, ==, 1);
    SessionTab *selected = g_ptr_array_index(restored, active);
    g_assert_cmpstr(selected->title, ==, first->title);
    g_assert_cmpstr(selected->uri, ==, first->uri);
    g_assert_cmpstr(selected->group, ==, first->group);
    g_assert_cmpstr(selected->space_id, ==, "work");
    g_assert_cmpuint(selected->last_used, ==, 42);
    g_assert_true(selected->keep_awake);
    g_assert_false(selected->pinned);
    g_ptr_array_remove_index(tabs, 2);
    g_ptr_array_remove_index(tabs, 0);
    tab_session_write(state, tabs, 0);
    g_autoptr(GPtrArray) empty = tab_session_read(state, &active);
    g_assert_cmpuint(empty->len, ==, 0);
}

static void closed_tabs(void) {
    GQueue closed = G_QUEUE_INIT;
    g_autoptr(SessionTab) blank = session_tab_new(NULL, FALSE);
    g_autoptr(SessionTab) secret = session_tab_new("https://private.example", TRUE);
    tab_remember_closed(&closed, blank);
    tab_remember_closed(&closed, secret);
    g_assert_true(g_queue_is_empty(&closed));
    for (guint i = 0; i < 30; i++) {
        g_autofree char *uri = g_strdup_printf("https://example.org/%u", i);
        g_autoptr(SessionTab) tab = session_tab_new(uri, FALSE);
        tab->group = g_strdup("Group");
        tab->pinned = TRUE;
        tab_remember_closed(&closed, tab);
    }
    g_assert_cmpuint(closed.length, ==, 25);
    SessionTab *tab = g_queue_peek_head(&closed);
    g_assert_true(tab->pinned);
    g_assert_cmpstr(tab->group, ==, "Group");
    g_assert_cmpstr(tab->uri, ==, "https://example.org/29");
    g_assert_cmpstr(((SessionTab *)g_queue_peek_tail(&closed))->uri, ==, "https://example.org/5");
    g_queue_clear_full(&closed, session_tab_free);
}

static void windows(void) {
    g_autoptr(GKeyFile) state = g_key_file_new();
    g_assert_cmpuint(tab_session_window_count(state), ==, 1);
    g_autoptr(GPtrArray) tabs = g_ptr_array_new_with_free_func(session_tab_free);
    g_ptr_array_add(tabs, session_tab_new("https://one.invalid", FALSE));
    tab_session_write_window(state, 0, tabs, 0, "personal");
    g_ptr_array_set_size(tabs, 0);
    g_ptr_array_add(tabs, session_tab_new("https://two.invalid", FALSE));
    g_ptr_array_add(tabs, session_tab_new("https://secret.invalid", TRUE));
    g_ptr_array_add(tabs, session_tab_new("https://three.invalid", FALSE));
    tab_session_write_window(state, 1, tabs, 2, "work");
    tab_session_finish_windows(state, 2);
    g_assert_cmpuint(tab_session_window_count(state), ==, 2);
    guint active = 0;
    g_autofree char *space = NULL;
    g_autoptr(GPtrArray) second = tab_session_read_window(state, 1, &active, &space);
    g_assert_cmpstr(space, ==, "work");
    g_assert_cmpuint(second->len, ==, 2);
    g_assert_cmpuint(active, ==, 1);
    g_assert_cmpstr(((SessionTab *)g_ptr_array_index(second, active))->uri, ==, "https://three.invalid");
    g_autoptr(GPtrArray) first = tab_session_read(state, &active);
    g_assert_cmpstr(((SessionTab *)g_ptr_array_index(first, active))->uri, ==, "https://one.invalid");
    g_autofree char *serialized = g_key_file_to_data(state, NULL, NULL);
    g_assert_null(strstr(serialized, "secret.invalid"));
    tab_session_finish_windows(state, 1);
    g_assert_false(g_key_file_has_group(state, "session-window-1"));
    g_key_file_set_integer(state, "session", "windows", G_MAXINT);
    g_assert_cmpuint(tab_session_window_count(state), ==, 1);
}

int main(int argc, char **argv) {
    g_test_init(&argc, &argv, NULL);
    g_test_add_func("/session/pins-and-selection", restore_pins);
    g_test_add_func("/session/short-lists", restore_short_lists);
    g_test_add_func("/session/empty", restore_empty);
    g_test_add_func("/session/private-round-trip", save_excludes_private);
    g_test_add_func("/session/closed-tabs", closed_tabs);
    g_test_add_func("/session/windows", windows);
    return g_test_run();
}
