#pragma once

#include <glib.h>

typedef struct {
    char *uri;
    char *group;
    gboolean pinned;
} SessionTab;

/* Returns a GPtrArray of SessionTab in display order, owned by the caller. */
GPtrArray *tab_session_read(GKeyFile *state, guint *active);
