#include "tab_session.h"

static void session_tab_free(gpointer data) {
    SessionTab *tab = data;
    g_free(tab->uri);
    g_free(tab->group);
    g_free(tab);
}

GPtrArray *tab_session_read(GKeyFile *state, guint *active) {
    gsize count = 0, group_count = 0, pin_count = 0;
    g_auto(GStrv) uris = g_key_file_get_string_list(state, "session", "tabs", &count, NULL);
    g_auto(GStrv) groups = g_key_file_get_string_list(state, "session", "groups", &group_count, NULL);
    g_auto(GStrv) pins = g_key_file_get_string_list(state, "session", "pinned", &pin_count, NULL);
    int selected = g_key_file_get_integer(state, "session", "active", NULL);
    if (selected < 0 || (gsize)selected >= count) selected = 0;

    /* Top tabs can be dragged across the pinned boundary. Restore pins first,
     * preserving order and matching groups and selection by original index. */
    GPtrArray *tabs = g_ptr_array_new_with_free_func(session_tab_free);
    *active = 0;
    for (int pass = 0; pass < 2; pass++) {
        for (gsize i = 0; i < count; i++) {
            gboolean pinned = i < pin_count && g_str_equal(pins[i], "true");
            if (pinned != (pass == 0)) continue;
            SessionTab *tab = g_new0(SessionTab, 1);
            tab->uri = g_strdup(*uris[i] ? uris[i] : "about:blank");
            if (i < group_count && *groups[i]) tab->group = g_strdup(groups[i]);
            tab->pinned = pinned;
            if (i == (gsize)selected) *active = tabs->len;
            g_ptr_array_add(tabs, tab);
        }
    }
    return tabs;
}
