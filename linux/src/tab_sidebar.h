#pragma once

#include <gtk/gtk.h>

typedef struct {
    GtkNotebook *tabs;
    GtkWidget *scroll;
    GtkWidget *pins;
    GtkWidget *rows;
    GtkWidget *selected;
    GCallback close_tab;
} TabSidebar;

void tab_sidebar_init(TabSidebar *sidebar, GtkNotebook *tabs,
                      GtkWidget *new_tab, GCallback close_tab);
void tab_sidebar_append(TabSidebar *sidebar, GtkWidget *page);
void tab_sidebar_refresh(TabSidebar *sidebar);
void tab_sidebar_select(TabSidebar *sidebar, GtkWidget *page);
