#pragma once

#include <gtk/gtk.h>

typedef enum {
    TAB_INFO, TAB_PIN, TAB_RELOAD, TAB_DUPLICATE, TAB_COPY_ADDRESS, TAB_MUTE,
    TAB_MOVE, TAB_SPLIT, TAB_SLEEP, TAB_KEEP_AWAKE, TAB_CLOSE, TAB_CLOSE_BELOW, TAB_CLOSE_OTHERS
} TabAction;

typedef struct {
    void (*action)(GtkWidget *page, TabAction action);
    gboolean (*drop)(GtkWidget *page, GtkWidget *destination);
} TabActions;

/* The page is a stable notebook child. Labels may be rebuilt or reordered. */
void tab_actions_attach(GtkWidget *label, GtkWidget *page, const TabActions *actions,
                        gboolean draggable);
void tab_actions_drop_zone(GtkWidget *stack, const TabActions *actions);
void tab_actions_popup(GtkWidget *anchor, GtkWidget *page, const TabActions *actions,
                       double x, double y);
