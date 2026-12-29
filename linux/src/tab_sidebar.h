#pragma once

#include <gtk/gtk.h>
#include "tab_actions.h"

typedef struct {
    GtkNotebook *tabs;
    GtkWidget *scroll;
    GtkWidget *pins;
    GtkWidget *rows;
    GtkWidget *selected;
    gboolean icons_only;
    GCallback close_tab;
    const TabActions *actions;
} TabSidebar;

void tab_sidebar_init(TabSidebar *sidebar, GtkNotebook *tabs,
                      GtkWidget *new_tab, GCallback close_tab);
void tab_sidebar_append(TabSidebar *sidebar, GtkWidget *page);
void tab_sidebar_refresh(TabSidebar *sidebar);
void tab_sidebar_select(TabSidebar *sidebar, GtkWidget *page);
void tab_sidebar_update_icon(GtkWidget *page, GdkPaintable *icon, gboolean playing, gboolean muted);
