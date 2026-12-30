#include "split_view.h"

void split_view_init(SplitView *split, GtkStack *stack) {
    split->stack = stack;
    gtk_stack_set_hhomogeneous(stack, FALSE);
    gtk_stack_set_vhomogeneous(stack, FALSE);
    GdkDisplay *display = gtk_widget_get_display(GTK_WIDGET(stack));
    if (g_object_get_data(G_OBJECT(display), "search-split_view-style")) return;
    g_object_set_data(G_OBJECT(display), "search-split_view-style", GINT_TO_POINTER(1));
    GtkCssProvider *css = gtk_css_provider_new();
    gtk_css_provider_load_from_string(css,
        ".search-pane { padding: 2px; border-radius: 6px; }"
        ".search-pane.focused { background-color: @theme_selected_bg_color; }"
        "paned.search-split > separator { min-width: 5px; background: transparent; }");
    gtk_style_context_add_provider_for_display(display,
        GTK_STYLE_PROVIDER(css), GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    g_object_unref(css);
}

gboolean split_view_contains(const SplitView *split, GtkWidget *view) {
    for (guint i = 0; i < split->count; i++)
        if (split->views[i] == view) return TRUE;
    return FALSE;
}

GtkWidget *split_view_adjacent(const SplitView *split, GtkWidget *active, int direction) {
    for (int i = 0; i < (int)split->count; i++) {
        int next = i + direction;
        if (split->views[i] == active && next >= 0 && next < (int)split->count)
            return split->views[next];
    }
    return NULL;
}

void split_view_present(SplitView *split, GtkWidget *view) {
    if (!view) return;
    split->changing = TRUE;
    if (split_view_contains(split, view)) {
        for (guint i = 0; i < split->count; i++) {
            if (split->views[i] == view) gtk_widget_add_css_class(split->frames[i], "focused");
            else gtk_widget_remove_css_class(split->frames[i], "focused");
        }
        gtk_stack_set_visible_child(split->stack, split->root);
    } else {
        gtk_stack_set_visible_child(split->stack, view);
    }
    split->changing = FALSE;
}

/* Reparent only on structural changes. The same WebKit instances retain
 * document state, scroll positions, forms and navigation history. */
static void rebuild(SplitView *split, GtkWidget **views, guint count) {
    split->changing = TRUE;
    int width = gtk_widget_get_width(GTK_WIDGET(split->stack));
    for (guint i = 0; i < split->count; i++) {
        GtkWidget *view = g_object_ref(split->views[i]);
        gtk_box_remove(GTK_BOX(split->frames[i]), view);
        gtk_stack_add_child(split->stack, view);
        g_object_unref(view);
        split->views[i] = NULL;
        split->frames[i] = NULL;
    }
    if (split->root) gtk_stack_remove(split->stack, split->root);
    split->root = NULL;
    split->count = 0;
    if (count >= 2) {
        split->count = count;
        for (guint i = 0; i < count; i++) {
            GtkWidget *view = g_object_ref(views[i]);
            gtk_stack_remove(split->stack, view);
            GtkWidget *frame = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
            gtk_widget_add_css_class(frame, "search-pane");
            gtk_box_append(GTK_BOX(frame), view);
            g_object_unref(view);
            split->views[i] = view;
            split->frames[i] = frame;
        }
        GtkWidget *right = split->frames[count - 1];
        for (int i = (int)count - 2; i >= 0; i--) {
            GtkWidget *pane = gtk_paned_new(GTK_ORIENTATION_HORIZONTAL);
            gtk_widget_add_css_class(pane, "search-split");
            gtk_paned_set_wide_handle(GTK_PANED(pane), TRUE);
            gtk_paned_set_start_child(GTK_PANED(pane), split->frames[i]);
            gtk_paned_set_end_child(GTK_PANED(pane), right);
            gtk_paned_set_resize_start_child(GTK_PANED(pane), TRUE);
            gtk_paned_set_resize_end_child(GTK_PANED(pane), TRUE);
            if (width > 0) gtk_paned_set_position(GTK_PANED(pane), width / (int)count);
            right = pane;
        }
        split->root = right;
        gtk_stack_add_child(split->stack, right);
    }
    split->changing = FALSE;
}

gboolean split_view_add(SplitView *split, GtkWidget *active, GtkWidget *next) {
    if (!active || !next || active == next || split_view_contains(split, next)) return FALSE;
    GtkWidget *views[SPLIT_MAX_PAGES] = {active};
    guint count = 1;
    if (split_view_contains(split, active)) {
        if (split->count >= SPLIT_MAX_PAGES) return FALSE;
        count = split->count;
        for (guint i = 0; i < count; i++) views[i] = split->views[i];
    }
    views[count++] = next;
    rebuild(split, views, count);
    split_view_present(split, next);
    return TRUE;
}

void split_view_remove(SplitView *split, GtkWidget *view) {
    if (split_view_contains(split, view)) {
        GtkWidget *views[SPLIT_MAX_PAGES] = {0};
        guint count = 0;
        for (guint i = 0; i < split->count; i++)
            if (split->views[i] != view) views[count++] = split->views[i];
        rebuild(split, views, count);
    }
    split->changing = TRUE;
    gtk_stack_remove(split->stack, view);
    split->changing = FALSE;
}

void split_view_separate(SplitView *split) {
    if (split->root) rebuild(split, NULL, 0);
}
