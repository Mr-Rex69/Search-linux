#include "tab_session.h"
#include <string.h>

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

/* Index zero keeps the existing session keys for single-window profiles. */
static char *window_key(guint index) {
    return index == 0 ? g_strdup("session") : g_strdup_printf("session-window-%u", index);
}

guint tab_session_window_count(GKeyFile *state) {
    int requested = g_key_file_get_integer(state, "session", "windows", NULL);
    guint count = 1;
    while ((int)count < requested) {
        g_autofree char *key = window_key(count);
        if (!g_key_file_has_key(state, key, "tabs", NULL)) break;
        count++;
    }
    return count;
}

void tab_session_finish_windows(GKeyFile *state, guint count) {
    g_auto(GStrv) groups = g_key_file_get_groups(state, NULL);
    for (int i = 0; groups[i]; i++) {
        const char *prefix = "session-window-";
        if (!g_str_has_prefix(groups[i], prefix)) continue;
        guint64 index = 0;
        if (g_ascii_string_to_unsigned(groups[i] + strlen(prefix), 10, 1, G_MAXUINT, &index, NULL) &&
            index >= count) g_key_file_remove_group(state, groups[i], NULL);
    }
    g_key_file_set_integer(state, "session", "windows", count);
}

void tab_session_write(GKeyFile *state, const GPtrArray *tabs, guint active) {
    tab_session_write_window(state, 0, tabs, active, NULL);
}

void tab_session_write_window(GKeyFile *state, guint index, const GPtrArray *tabs,
                              guint active, const char *space) {
    g_autofree char *key = window_key(index);
    if (space) g_key_file_set_string(state, key, "active-space", space);
    else g_key_file_remove_key(state, key, "active-space", NULL);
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
    g_key_file_set_string_list(state, key, "tabs", uris, count);
    g_key_file_set_string_list(state, key, "titles", titles, count);
    g_key_file_set_string_list(state, key, "groups", groups, count);
    g_key_file_set_string_list(state, key, "pinned", pins, count);
    g_key_file_set_string_list(state, key, "spaces", spaces, count);
    g_key_file_set_boolean_list(state, key, "keep-awake", awake, count);
    g_key_file_set_integer_list(state, key, "recent", recent, count);
    g_key_file_set_integer(state, key, "active", (int)selected);
}

GPtrArray *tab_session_read(GKeyFile *state, guint *active) {
    return tab_session_read_window(state, 0, active, NULL);
}

GPtrArray *tab_session_read_window(GKeyFile *state, guint index, guint *active, char **space) {
    g_autofree char *key = window_key(index);
    if (space) *space = g_key_file_get_string(state, key, "active-space", NULL);
    gsize count = 0, title_count = 0, group_count = 0, pin_count = 0;
    g_auto(GStrv) uris = g_key_file_get_string_list(state, key, "tabs", &count, NULL);
    g_auto(GStrv) titles = g_key_file_get_string_list(state, key, "titles", &title_count, NULL);
    g_auto(GStrv) groups = g_key_file_get_string_list(state, key, "groups", &group_count, NULL);
    g_auto(GStrv) pins = g_key_file_get_string_list(state, key, "pinned", &pin_count, NULL);
    gsize space_count = 0, recent_count = 0, awake_count = 0;
    g_autofree gboolean *awake = g_key_file_get_boolean_list(state, key, "keep-awake", &awake_count, NULL);
    g_autofree int *recent = g_key_file_get_integer_list(state, key, "recent", &recent_count, NULL);
    g_auto(GStrv) spaces = g_key_file_get_string_list(state, key, "spaces", &space_count, NULL);
    int selected = g_key_file_get_integer(state, key, "active", NULL);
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
