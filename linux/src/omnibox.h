#pragma once

#include <gtk/gtk.h>
#include "suggestions.h"
#include "engine_suggest.h"

typedef enum {
    OMNI_ADDRESS,
    OMNI_TABS,
    OMNI_CYCLE
} OmniboxMode;

typedef Suggestions *(*OmniboxLookup)(gpointer user_data, const char *text, gboolean tabs_only);
typedef void (*OmniboxCommit)(gpointer user_data, int tab_id, const char *uri);

typedef struct {
    GtkWidget *overlay;
    GtkWidget *panel;
    GtkWidget *entry;
    GtkWidget *scroll;
    GtkWidget *list;
    GtkWidget *empty;
    GtkWidget *hint;
    OmniboxMode mode;
    Suggestions *matches;
    EngineSuggest provider;
    GKeyFile *state;
    OmniboxLookup lookup;
    OmniboxCommit commit;
    gpointer data;
    gboolean resetting;
} Omnibox;

void omnibox_init(Omnibox *box, GtkOverlay *parent, GKeyFile *state, OmniboxLookup lookup,
                  OmniboxCommit commit, gpointer user_data);
void omnibox_open(Omnibox *box, OmniboxMode mode, const char *text);
void omnibox_hide(Omnibox *box);
gboolean omnibox_visible(Omnibox *box);
gboolean omnibox_key(Omnibox *box, guint keyval, GdkModifierType modifiers);
void omnibox_release(Omnibox *box, guint keyval);
