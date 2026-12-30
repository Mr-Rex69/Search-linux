#pragma once

#include <gtk/gtk.h>
#include "spaces.h"

typedef void (*SpaceTransfer)(GtkWidget *page, Space *target);
typedef gboolean (*SpaceRemove)(gpointer data, Space *space, GError **error);
typedef void (*SpaceChanged)(gpointer data, Space *space);

typedef struct {
    GtkWindow *parent;
    GtkWidget *button;
    GtkWidget *popup;
    gboolean compact;
    Spaces *spaces;
    GKeyFile *state;
    SpaceChanged change;
    SpaceRemove remove;
    gpointer data;
} SpacePanel;

void space_panel_init(SpacePanel *panel, GtkWindow *parent, Spaces *spaces, GKeyFile *state,
                      SpaceChanged change, SpaceRemove remove, gpointer data);
void space_panel_manage(SpacePanel *panel);
void space_panel_update(SpacePanel *panel);
void space_panel_move_tab(SpacePanel *panel, GtkWidget *page, gboolean private, SpaceTransfer transfer);
void space_panel_routes(SpacePanel *panel);
