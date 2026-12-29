#pragma once

#include <gtk/gtk.h>

#define SPLIT_MAX_PAGES 4

/* The stack owns every awake view, directly or through one split tree.
 * A notebook selection supplies the focused page independently of layout. */
typedef struct {
    GtkStack *stack;
    GtkWidget *root;
    GtkWidget *views[SPLIT_MAX_PAGES];
    GtkWidget *frames[SPLIT_MAX_PAGES];
    guint count;
    gboolean changing;
} SplitView;

void split_view_init(SplitView *split, GtkStack *stack);
gboolean split_view_contains(const SplitView *split, GtkWidget *view);
gboolean split_view_add(SplitView *split, GtkWidget *active, GtkWidget *next);
void split_view_present(SplitView *split, GtkWidget *view);
void split_view_remove(SplitView *split, GtkWidget *view);
void split_view_separate(SplitView *split);
GtkWidget *split_view_adjacent(const SplitView *split, GtkWidget *active, int direction);
