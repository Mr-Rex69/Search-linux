#pragma once

#include <gtk/gtk.h>
#include "spaces.h"

typedef void (*SpaceChanged)(gpointer data, Space *space);

typedef struct {
    GtkWindow *parent;
    GtkWidget *button;
    GtkWidget *popup;
    gboolean compact;
    Spaces *spaces;
    SpaceChanged change;
    gpointer data;
} SpacePanel;

void space_panel_init(SpacePanel *panel, GtkWindow *parent, Spaces *spaces,
                      SpaceChanged change, gpointer data);
void space_panel_manage(SpacePanel *panel);
void space_panel_update(SpacePanel *panel);
