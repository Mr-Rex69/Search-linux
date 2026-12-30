#pragma once

#include <glib.h>

typedef enum {
    PICK_TAB,
    PICK_BOOKMARK,
    PICK_HISTORY,
    PICK_ENGINE
} PickSource;

typedef struct {
    PickSource source;
    char *uri;
    char *title;
    char *group;
    int tab_id;
    guint64 recency;
    guint score;
} SearchPick;

typedef struct {
    GPtrArray *items;
    char **words;
    gboolean private_tab;
    gboolean tabs_only;
} Suggestions;

Suggestions *suggestions_new(const char *text, gboolean private_tab, gboolean tabs_only);
void suggestions_add_tab(Suggestions *matches, int id, const char *title,
                         const char *uri, const char *group, gboolean private_tab,
                         guint64 recency);
void suggestions_finish(Suggestions *matches, GKeyFile *state);
void suggestions_add_engine(Suggestions *matches, const char *query, const char *engine);
void suggestions_free(Suggestions *matches);
G_DEFINE_AUTOPTR_CLEANUP_FUNC(Suggestions, suggestions_free)

void history_visit(GKeyFile *state, const char *uri);
void history_set_title(GKeyFile *state, const char *uri, const char *title);
