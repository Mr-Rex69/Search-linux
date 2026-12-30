#include "tab_sidebar.h"

static void select_page(GtkButton *button, GtkWidget *page) {
    GtkNotebook *tabs = g_object_get_data(G_OBJECT(button), "notebook");
    int position = gtk_notebook_page_num(tabs, page);
    const TabActions *actions = g_object_get_data(G_OBJECT(button), "tab-actions");
    if (actions && position >= 0 && position == gtk_notebook_get_current_page(tabs))
        actions->action(page, TAB_INFO);
    else if (position >= 0)
        gtk_notebook_set_current_page(tabs, position);
}

static gboolean initial(GBinding *binding, const GValue *from, GValue *to,
                        gpointer data) {
    (void)binding;
    (void)data;
    const char *title = g_value_get_string(from);
    gunichar letter = title && *title ? g_utf8_get_char(title) : '?';
    char text[7] = {0};
    g_unichar_to_utf8(g_unichar_toupper(letter), text);
    g_value_set_string(to, text);
    return TRUE;
}

static void render_icon(GtkWidget *page) {
    GtkWidget *button = g_object_get_data(G_OBJECT(page), "sidebar-button");
    if (!button) return;
    GtkWidget *image = g_object_get_data(G_OBJECT(button), "image");
    GtkWidget *letter = g_object_get_data(G_OBJECT(button), "letter");
    GdkPaintable *icon = g_object_get_data(G_OBJECT(page), "tab-icon");
    gboolean playing = g_object_get_data(G_OBJECT(page), "playing") != NULL;
    gboolean muted = g_object_get_data(G_OBJECT(page), "muted") != NULL;
    gboolean private_tab = g_object_get_data(G_OBJECT(page), "private-tab") != NULL;
    if (muted || playing)
        gtk_image_set_from_icon_name(GTK_IMAGE(image),
            muted ? "audio-volume-muted-symbolic" : "audio-volume-high-symbolic");
    else if (private_tab) gtk_image_set_from_icon_name(GTK_IMAGE(image), "view-conceal-symbolic");
    else gtk_image_set_from_paintable(GTK_IMAGE(image), icon);
    gboolean show_image = icon || playing || muted || private_tab;
    gtk_widget_set_visible(image, show_image);
    gtk_widget_set_visible(letter, !show_image);
}

void tab_sidebar_update_icon(GtkWidget *page, GdkPaintable *icon, gboolean playing, gboolean muted) {
    g_object_set_data_full(G_OBJECT(page), "tab-icon", icon ? g_object_ref(icon) : NULL, g_object_unref);
    g_object_set_data(G_OBJECT(page), "playing", GINT_TO_POINTER(playing));
    g_object_set_data(G_OBJECT(page), "muted", GINT_TO_POINTER(muted));
    render_icon(page);
}

static void append_page(TabSidebar *sidebar, GtkWidget *page, guint pin_index) {
    GtkWidget *title = g_object_get_data(G_OBJECT(page), "tab-title");
    gboolean pinned = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(page), "pinned"));
    GtkWidget *button = gtk_button_new();
    gtk_widget_add_css_class(button, "flat");
    g_object_set_data(G_OBJECT(button), "notebook", sidebar->tabs);
    g_signal_connect_object(button, "clicked", G_CALLBACK(select_page), page, 0);
    g_object_bind_property(title, "label", button, "tooltip-text", G_BINDING_SYNC_CREATE);

    GtkWidget *body = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 7);
    GtkWidget *image = gtk_image_new();
    GtkWidget *letter = gtk_label_new(NULL);
    gtk_widget_add_css_class(letter, "tab-letter");
    gtk_widget_set_size_request(letter, 16, 16);
    gtk_image_set_pixel_size(GTK_IMAGE(image), 16);
    g_object_bind_property_full(title, "label", letter, "label",
        G_BINDING_SYNC_CREATE, initial, NULL, NULL, NULL);
    gtk_box_append(GTK_BOX(body), image);
    gtk_box_append(GTK_BOX(body), letter);
    gtk_button_set_child(GTK_BUTTON(button), body);
    g_object_set_data(G_OBJECT(button), "image", image);
    g_object_set_data(G_OBJECT(button), "letter", letter);
    if (sidebar->actions) tab_actions_attach(button, page, sidebar->actions, TRUE);
    if (pinned) {
        gtk_widget_set_halign(body, GTK_ALIGN_CENTER);
        gtk_widget_add_css_class(button, "search-pin");
        gtk_widget_set_size_request(button, 36, 34);
        guint columns = sidebar->icons_only ? 1 : 5;
        gtk_grid_attach(GTK_GRID(sidebar->pins), button,
                        pin_index % columns, pin_index / columns, 1, 1);
    } else {
        GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
        GtkWidget *label = gtk_label_new(NULL);
        gtk_label_set_xalign(GTK_LABEL(label), 0);
        gtk_label_set_ellipsize(GTK_LABEL(label), PANGO_ELLIPSIZE_END);
        gtk_widget_set_hexpand(button, TRUE);
        gtk_widget_add_css_class(row, "tab-row");
        gtk_widget_set_hexpand(label, TRUE);
        gtk_box_append(GTK_BOX(body), label);
        g_object_bind_property(title, "label", label, "label", G_BINDING_SYNC_CREATE);
        GtkWidget *close = gtk_button_new_from_icon_name("window-close-symbolic");
        gtk_widget_add_css_class(close, "flat");
        gtk_widget_add_css_class(close, "tab-close");
        gtk_widget_set_tooltip_text(close, "Close tab");
        g_signal_connect_object(close, "clicked", sidebar->close_tab, page, 0);
        if (sidebar->icons_only) {
            gtk_widget_set_visible(label, FALSE);
            gtk_widget_set_visible(close, FALSE);
            gtk_widget_set_halign(body, GTK_ALIGN_CENTER);
        }
        gtk_box_append(GTK_BOX(row), button);
        gtk_box_append(GTK_BOX(row), close);
        gtk_box_append(GTK_BOX(sidebar->rows), row);
    }
    g_object_set_data(G_OBJECT(page), "sidebar-button", button);
    render_icon(page);
}

static gboolean reveal_selected(GtkWidget *scroll, GdkFrameClock *clock, gpointer data) {
    (void)clock;
    TabSidebar *sidebar = data;
    graphene_rect_t bounds;
    GtkWidget *viewport = gtk_scrolled_window_get_child(GTK_SCROLLED_WINDOW(scroll));
    GtkWidget *content = gtk_viewport_get_child(GTK_VIEWPORT(viewport));
    if (sidebar->selected && gtk_widget_compute_bounds(sidebar->selected, content, &bounds)) {
        GtkAdjustment *adjustment =
            gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(scroll));
        gtk_adjustment_clamp_page(adjustment, bounds.origin.y,
                                  bounds.origin.y + bounds.size.height);
    }
    return G_SOURCE_REMOVE;
}

void tab_sidebar_select(TabSidebar *sidebar, GtkWidget *page) {
    if (sidebar->selected) {
        gtk_widget_remove_css_class(sidebar->selected, "active-tab");
        gtk_widget_remove_css_class(gtk_widget_get_parent(sidebar->selected), "active-row");
    }
    sidebar->selected = page ? g_object_get_data(G_OBJECT(page), "sidebar-button") : NULL;
    if (sidebar->selected) {
        gtk_widget_add_css_class(sidebar->selected, "active-tab");
        if (!gtk_widget_has_css_class(sidebar->selected, "search-pin"))
            gtk_widget_add_css_class(gtk_widget_get_parent(sidebar->selected), "active-row");
        if (gtk_widget_get_visible(sidebar->scroll))
            gtk_widget_add_tick_callback(sidebar->scroll, reveal_selected, sidebar, NULL);
    }
}

void tab_sidebar_append(TabSidebar *sidebar, GtkWidget *page) {
    if (!gtk_widget_get_visible(page)) return;
    append_page(sidebar, page, 0);
    int current = gtk_notebook_get_current_page(sidebar->tabs);
    if (gtk_notebook_get_nth_page(sidebar->tabs, current) == page)
        tab_sidebar_select(sidebar, page);
}

/* The notebook owns the pages and their order. Only structural changes rebuild
 * the buttons. Title updates flow through bindings, including group renames. */
void tab_sidebar_refresh(TabSidebar *sidebar) {
    sidebar->selected = NULL;
    GtkWidget *child;
    while ((child = gtk_widget_get_first_child(sidebar->pins)))
        gtk_grid_remove(GTK_GRID(sidebar->pins), child);
    while ((child = gtk_widget_get_first_child(sidebar->rows)))
        gtk_box_remove(GTK_BOX(sidebar->rows), child);
    guint pins = 0;
    int count = gtk_notebook_get_n_pages(sidebar->tabs);
    for (int i = 0; i < count; i++) {
        GtkWidget *page = gtk_notebook_get_nth_page(sidebar->tabs, i);
        if (!gtk_widget_get_visible(page)) {
            g_object_set_data(G_OBJECT(page), "sidebar-button", NULL);
            continue;
        }
        append_page(sidebar, page, pins);
        if (g_object_get_data(G_OBJECT(page), "pinned")) pins++;
    }
    gtk_widget_set_visible(sidebar->pins, pins > 0);
    int current = gtk_notebook_get_current_page(sidebar->tabs);
    tab_sidebar_select(sidebar, gtk_notebook_get_nth_page(sidebar->tabs, current));
}

void tab_sidebar_init(TabSidebar *sidebar, GtkNotebook *tabs,
                      GtkWidget *new_tab, GCallback close_tab) {
    sidebar->tabs = tabs;
    sidebar->close_tab = close_tab;
    sidebar->scroll = gtk_scrolled_window_new();
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(sidebar->scroll),
                                   GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_widget_set_vexpand(sidebar->scroll, TRUE);
    gtk_widget_add_css_class(sidebar->scroll, "search-tabs");
    GtkWidget *content = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    sidebar->pins = gtk_grid_new();
    gtk_widget_set_visible(sidebar->pins, FALSE);
    gtk_widget_set_halign(sidebar->pins, GTK_ALIGN_START);
    gtk_grid_set_column_homogeneous(GTK_GRID(sidebar->pins), TRUE);
    gtk_grid_set_column_spacing(GTK_GRID(sidebar->pins), 4);
    gtk_grid_set_row_spacing(GTK_GRID(sidebar->pins), 4);
    sidebar->rows = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
    gtk_box_append(GTK_BOX(content), sidebar->pins);
    gtk_box_append(GTK_BOX(content), sidebar->rows);
    gtk_box_append(GTK_BOX(content), new_tab);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(sidebar->scroll), content);

    GdkDisplay *display = gtk_widget_get_display(sidebar->scroll);
    if (g_object_get_data(G_OBJECT(display), "search-tab_sidebar-style")) return;
    g_object_set_data(G_OBJECT(display), "search-tab_sidebar-style", GINT_TO_POINTER(1));
    GtkCssProvider *css = gtk_css_provider_new();
    gtk_css_provider_load_from_string(css,
        ".search-chrome { background-color: @theme_base_color; color: @theme_text_color; }"
        ".search-chrome .nav button { min-width: 22px; min-height: 24px; padding: 2px; border-radius: 7px; }"
        ".search-chrome .nav image { -gtk-icon-size: 15px; }"
        ".search-chrome .nav button:not(:hover) { color: alpha(@theme_text_color, 0.62); }"
        ".search-tabs .tab-row:not(:hover):not(:focus-within) .tab-close { opacity: 0; }"
        ".search-tabs .tab-row .tab-letter { border-radius: 4px; background-color: alpha(currentColor, 0.075);"
        " font-size: 0.8em; font-weight: bold; }"
        ".search-tabs button { padding: 2px 8px; min-height: 24px; min-width: 16px; border-radius: 8px; }"
        ".search-tabs .tab-row { border-radius: 8px; }"
        ".search-tabs .tab-row button { background: transparent; box-shadow: none; }"
        ".search-tabs .tab-row button.tab-close { min-width: 16px; min-height: 16px; padding: 3px; margin: 3px; }"
        ".search-tabs .tab-close image { -gtk-icon-size: 13px; }"
        ".search-tabs .tab-row:not(.active-row):not(:hover) label { color: alpha(@theme_text_color, 0.61); }"
        ".search-tabs button.search-pin { padding: 2px; font-weight: bold;"
        " background-color: alpha(currentColor, 0.046); }"
        ".search-tabs button.search-pin:not(.active-tab):not(:hover) label { opacity: 0.60; }"
        ".search-tabs .tab-row:hover, .search-tabs button.search-pin:hover { background-color: alpha(currentColor, 0.045); }"
        ".search-tabs .tab-row.active-row, .search-tabs button.search-pin.active-tab,"
        ".search-tabs .tab-row button.tab-close:hover { background-color: alpha(currentColor, 0.078); }"
        ".search-edge { background: alpha(@theme_text_color, 0.09); }"
        ".search-edge:hover { background: @theme_selected_bg_color; }");
    gtk_style_context_add_provider_for_display(display,
        GTK_STYLE_PROVIDER(css), GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    g_object_unref(css);
}
