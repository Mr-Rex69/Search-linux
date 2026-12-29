#include "tab_session.h"

SessionTab *session_tab_new(const char *uri, gboolean private_tab) {
    SessionTab *tab = g_new0(SessionTab, 1);
    tab->uri = g_strdup(uri && *uri ? uri : "about:blank");
    tab->private_tab = private_tab;
    return tab;
}

SessionTab *session_tab_copy(const SessionTab *tab) {
    SessionTab *copy = session_tab_new(tab->uri, tab->private_tab);
    copy->title = g_strdup(tab->title);
    copy->group = g_strdup(tab->group);
    copy->space_id = g_strdup(tab->space_id);
    copy->last_used = tab->last_used;
    copy->pinned = tab->pinned;
    copy->keep_awake = tab->keep_awake;
    return copy;
}

void session_tab_free(gpointer data) {
    SessionTab *tab = data;
    if (!tab) return;
    g_free(tab->uri);
    g_free(tab->title);
    g_free(tab->group);
    g_free(tab->space_id);
    g_free(tab);
}

void tab_remember_closed(GQueue *closed, const SessionTab *tab) {
    if (tab->private_tab || g_str_equal(tab->uri, "about:blank")) return;
    g_queue_push_head(closed, session_tab_copy(tab));
    if (closed->length > 25) session_tab_free(g_queue_pop_tail(closed));
}

void tab_session_write(GKeyFile *state, const GPtrArray *tabs, guint active) {
    /* Use the same index for all lists, even with legacy untitled tabs. */
    g_autofree const char **uris = g_new0(const char *, tabs->len + 1);
    g_autofree const char **titles = g_new0(const char *, tabs->len + 1);
    g_autofree const char **groups = g_new0(const char *, tabs->len + 1);
    g_autofree const char **spaces = g_new0(const char *, tabs->len + 1);
    g_autofree const char **pins = g_new0(const char *, tabs->len + 1);
    g_autofree gboolean *awake = g_new0(gboolean, tabs->len + 1);
    g_autofree int *recent = g_new0(int, tabs->len + 1);
    guint count = 0, selected = 0;
    for (guint i = 0; i < tabs->len; i++) {
        const SessionTab *tab = g_ptr_array_index(tabs, i);
        if (tab->private_tab) continue;
        if (i <= active) selected = count;
        awake[count] = tab->keep_awake;
        recent[count] = (int)MIN(tab->last_used, G_MAXINT);
        uris[count] = tab->uri;
        titles[count] = tab->title ? tab->title : "";
        groups[count] = tab->group ? tab->group : "";
        spaces[count] = tab->space_id ? tab->space_id : "";
        pins[count] = tab->pinned ? "true" : "false";
        count++;
    }
    g_key_file_set_string_list(state, "session", "tabs", uris, count);
    g_key_file_set_string_list(state, "session", "titles", titles, count);
    g_key_file_set_string_list(state, "session", "groups", groups, count);
    g_key_file_set_string_list(state, "session", "pinned", pins, count);
    g_key_file_set_string_list(state, "session", "spaces", spaces, count);
    g_key_file_set_boolean_list(state, "session", "keep-awake", awake, count);
    g_key_file_set_integer_list(state, "session", "recent", recent, count);
    g_key_file_set_integer(state, "session", "active", (int)selected);
}

GPtrArray *tab_session_read(GKeyFile *state, guint *active) {
    gsize count = 0, title_count = 0, group_count = 0, pin_count = 0;
    g_auto(GStrv) uris = g_key_file_get_string_list(state, "session", "tabs", &count, NULL);
    g_auto(GStrv) titles = g_key_file_get_string_list(state, "session", "titles", &title_count, NULL);
    g_auto(GStrv) groups = g_key_file_get_string_list(state, "session", "groups", &group_count, NULL);
    g_auto(GStrv) pins = g_key_file_get_string_list(state, "session", "pinned", &pin_count, NULL);
    gsize space_count = 0, recent_count = 0, awake_count = 0;
    g_autofree gboolean *awake = g_key_file_get_boolean_list(state, "session", "keep-awake", &awake_count, NULL);
    g_autofree int *recent = g_key_file_get_integer_list(state, "session", "recent", &recent_count, NULL);
    g_auto(GStrv) spaces = g_key_file_get_string_list(state, "session", "spaces", &space_count, NULL);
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
            SessionTab *tab = session_tab_new(uris[i], FALSE);
            if (i < title_count && *titles[i]) tab->title = g_strdup(titles[i]);
            if (i < group_count && *groups[i]) tab->group = g_strdup(groups[i]);
            if (i < space_count && *spaces[i]) tab->space_id = g_strdup(spaces[i]);
            if (i < recent_count && recent[i] > 0) tab->last_used = recent[i];
            if (i < awake_count) tab->keep_awake = awake[i];
            tab->pinned = pinned;
            if (i == (gsize)selected) *active = tabs->len;
            g_ptr_array_add(tabs, tab);
        }
    }
    return tabs;
}
