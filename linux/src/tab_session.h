#pragma once

#include <glib.h>

typedef struct {
    char *uri;
    char *title;
    char *group;
    char *space_id;
    guint64 last_used;
    gboolean pinned;
    gboolean keep_awake;
    gboolean private_tab;
} SessionTab;

SessionTab *session_tab_new(const char *uri, gboolean private_tab);
SessionTab *session_tab_copy(const SessionTab *tab);
void session_tab_free(gpointer data);
G_DEFINE_AUTOPTR_CLEANUP_FUNC(SessionTab, session_tab_free)

/* The caller owns the array and its SessionTab entries. Write borrows both. */
GPtrArray *tab_session_read(GKeyFile *state, guint *active);
void tab_session_write(GKeyFile *state, const GPtrArray *tabs, guint active);
void tab_remember_closed(GQueue *closed, const SessionTab *tab);

guint tab_session_window_count(GKeyFile *state);
void tab_session_finish_windows(GKeyFile *state, guint count);
void tab_session_write_window(GKeyFile *state, guint index, const GPtrArray *tabs,
                              guint active, const char *space);
GPtrArray *tab_session_read_window(GKeyFile *state, guint index, guint *active, char **space);
