#include "tab_sidebar.h"

static void close_page(GtkButton *button, GtkWidget *page) {
    (void)button;
    GtkNotebook *tabs = g_object_get_data(G_OBJECT(page), "tabs");
    gtk_notebook_remove_page(tabs, gtk_notebook_page_num(tabs, page));
}

static GtkWidget *add_page(TabSidebar *sidebar, const char *name) {
    GtkWidget *page = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    GtkWidget *title = gtk_label_new(name);
    g_object_set_data(G_OBJECT(page), "tab-title", title);
    g_object_set_data(G_OBJECT(page), "tabs", sidebar->tabs);
    gtk_notebook_append_page(sidebar->tabs, page, title);
    tab_sidebar_append(sidebar, page);
    return page;
}

static void switch_page(GtkNotebook *tabs, GtkWidget *page, guint index, TabSidebar *sidebar) {
    g_assert_true(gtk_notebook_get_nth_page(tabs, gtk_notebook_get_current_page(tabs)) == page);
    g_assert_cmpint(gtk_notebook_get_current_page(tabs), ==, (int)index);
    tab_sidebar_select(sidebar, page);
}

static void sidebar_interactions(void) {
    GtkWidget *window = gtk_window_new();
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_window_set_child(GTK_WINDOW(window), box);
    GtkNotebook *tabs = GTK_NOTEBOOK(gtk_notebook_new());
    gtk_notebook_set_show_tabs(tabs, FALSE);
    TabSidebar sidebar = {0};
    tab_sidebar_init(&sidebar, tabs, gtk_button_new(), G_CALLBACK(close_page));
    gtk_box_append(GTK_BOX(box), sidebar.scroll);
    gtk_box_append(GTK_BOX(box), GTK_WIDGET(tabs));
    g_signal_connect_after(tabs, "switch-page", G_CALLBACK(switch_page), &sidebar);
    GtkWidget *first = add_page(&sidebar, "First");
    GtkWidget *row = gtk_widget_get_first_child(sidebar.rows);
    GtkWidget *second = add_page(&sidebar, "Second");
    g_assert_true(row == gtk_widget_get_first_child(sidebar.rows));
    g_assert_false(gtk_widget_get_visible(sidebar.pins));
    g_signal_emit_by_name(g_object_get_data(G_OBJECT(second), "sidebar-button"), "clicked");
    g_assert_cmpint(gtk_notebook_get_current_page(tabs), ==, 1);
    g_assert_true(gtk_widget_has_css_class(sidebar.selected, "active-tab"));

    g_object_set_data(G_OBJECT(second), "pinned", GINT_TO_POINTER(TRUE));
    tab_sidebar_refresh(&sidebar);
    GtkWidget *pin = gtk_grid_get_child_at(GTK_GRID(sidebar.pins), 0, 0);
    g_assert_true(pin == sidebar.selected);
    g_assert_cmpstr(gtk_label_get_text(g_object_get_data(G_OBJECT(pin), "letter")), ==, "S");
    gtk_label_set_text(g_object_get_data(G_OBJECT(second), "tab-title"), "éclair");
    g_assert_cmpstr(gtk_label_get_text(g_object_get_data(G_OBJECT(pin), "letter")), ==, "É");
    g_assert_cmpstr(gtk_widget_get_tooltip_text(pin), ==, "éclair");

    tab_sidebar_update_icon(second, NULL, TRUE, FALSE);
    g_assert_true(gtk_widget_get_visible(g_object_get_data(G_OBJECT(pin), "image")));
    tab_sidebar_update_icon(second, NULL, FALSE, FALSE);
    g_assert_true(gtk_widget_get_visible(g_object_get_data(G_OBJECT(pin), "letter")));
    gtk_notebook_set_show_tabs(tabs, TRUE);
    gtk_notebook_set_current_page(tabs, 0);
    gtk_notebook_set_show_tabs(tabs, FALSE);
    g_assert_true(sidebar.selected == g_object_get_data(G_OBJECT(first), "sidebar-button"));
    row = gtk_widget_get_first_child(sidebar.rows);
    g_signal_emit_by_name(gtk_widget_get_last_child(row), "clicked");
    tab_sidebar_refresh(&sidebar);
    g_assert_cmpint(gtk_notebook_get_n_pages(tabs), ==, 1);
    g_assert_true(gtk_notebook_get_nth_page(tabs, 0) == second);
    g_assert_null(gtk_widget_get_first_child(sidebar.rows));
    g_signal_handlers_disconnect_by_data(tabs, &sidebar);
    gtk_window_destroy(GTK_WINDOW(window));
}

int main(int argc, char **argv) {
    g_test_init(&argc, &argv, NULL);
    if (!gtk_init_check()) {
        if (g_getenv("SEARCH_REQUIRE_TEST_DISPLAY")) g_error("GTK display unavailable");
        return 77; /* Meson skip when no display is available. */
    }
    g_test_add_func("/sidebar/interactions", sidebar_interactions);
    return g_test_run();
}
