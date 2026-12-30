#include "space_panel.h"

typedef struct {
    SpacePanel *panel;
    GtkWindow *window;
    GtkWidget *destination, *message, *site, *rules;
    GPtrArray *ids;
    SpaceTransfer transfer;
    gboolean private;
} SpaceDialog;

static void release(gpointer data) {
    SpaceDialog *dialog = data;
    g_ptr_array_unref(dialog->ids);
    g_free(dialog);
}

static GtkWidget *description(const char *text) {
    GtkWidget *label = gtk_label_new(text);
    gtk_label_set_wrap(GTK_LABEL(label), TRUE);
    gtk_label_set_xalign(GTK_LABEL(label), 0);
    return label;
}

static SpaceDialog *dialog_new(SpacePanel *panel, const char *title, gboolean move) {
    SpaceDialog *dialog = g_new0(SpaceDialog, 1);
    dialog->panel = panel;
    dialog->ids = g_ptr_array_new_with_free_func(g_free);
    dialog->window = GTK_WINDOW(gtk_window_new());
    gtk_window_set_title(dialog->window, title);
    gtk_window_set_transient_for(dialog->window, panel->parent);
    gtk_window_set_destroy_with_parent(dialog->window, TRUE);
    gtk_window_set_modal(dialog->window, TRUE);
    gtk_window_set_default_size(dialog->window, move ? 410 : 520, -1);
    g_object_set_data_full(G_OBJECT(dialog->window), "space-dialog", dialog, release);
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 14);
    gtk_widget_set_margin_top(box, 18);
    gtk_widget_set_margin_bottom(box, 18);
    gtk_widget_set_margin_start(box, 18);
    gtk_widget_set_margin_end(box, 18);
    gtk_window_set_child(dialog->window, box);
    GtkStringList *names = gtk_string_list_new(NULL);
    for (guint i = 0; i < panel->spaces->items->len; i++) {
        Space *space = g_ptr_array_index(panel->spaces->items, i);
        if (move && space == panel->spaces->active) continue;
        gtk_string_list_append(names, space->name);
        g_ptr_array_add(dialog->ids, g_strdup(space->id));
    }
    dialog->destination = gtk_drop_down_new(G_LIST_MODEL(names), NULL);
    gtk_widget_set_name(dialog->destination, "space-destination");
    gtk_accessible_update_property(GTK_ACCESSIBLE(dialog->destination), GTK_ACCESSIBLE_PROPERTY_LABEL,
                                   "Destination space", -1);
    dialog->message = description("");
    return dialog;
}

static Space *destination(SpaceDialog *dialog) {
    guint index = gtk_drop_down_get_selected(GTK_DROP_DOWN(dialog->destination));
    if (index >= dialog->ids->len) return NULL;
    return spaces_find(dialog->panel->spaces, g_ptr_array_index(dialog->ids, index));
}

static void explain_move(SpaceDialog *dialog) {
    Space *from = dialog->panel->spaces->active, *to = destination(dialog);
    const char *text = dialog->private
        ? "This tab will stay private and keep its temporary sign-ins."
        : from->shared && to && to->shared
        ? "These spaces share sign-ins. Your page will stay loaded."
        : "This page will reload with the destination’s sign-ins. Save any edits first. "
          "Back and forward history and link previews will be cleared for this tab.";
    gtk_label_set_text(GTK_LABEL(dialog->message), text);
}

static void move_clicked(GtkButton *button, GtkWidget *page) {
    GtkRoot *window = gtk_widget_get_root(GTK_WIDGET(button));
    SpaceDialog *dialog = g_object_get_data(G_OBJECT(window), "space-dialog");
    Space *target = destination(dialog);
    if (!target) return;
    dialog->transfer(page, target);
    gtk_window_destroy(GTK_WINDOW(window));
}

void space_panel_move_tab(SpacePanel *panel, GtkWidget *page, gboolean private, SpaceTransfer transfer) {
    if (panel->spaces->items->len <= 1) {
        space_panel_manage(panel);
        return;
    }
    SpaceDialog *dialog = dialog_new(panel, "Move tab to space", TRUE);
    dialog->private = private;
    dialog->transfer = transfer;
    GtkBox *box = GTK_BOX(gtk_window_get_child(dialog->window));
    gtk_box_append(box, description("Choose where this tab should go."));
    gtk_box_append(box, dialog->destination);
    gtk_box_append(box, dialog->message);
    g_signal_connect_swapped(dialog->destination, "notify::selected", G_CALLBACK(explain_move), dialog);
    explain_move(dialog);
    GtkWidget *buttons = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_widget_set_halign(buttons, GTK_ALIGN_END);
    GtkWidget *cancel = gtk_button_new_with_label("Cancel");
    g_signal_connect_swapped(cancel, "clicked", G_CALLBACK(gtk_window_destroy), dialog->window);
    gtk_box_append(GTK_BOX(buttons), cancel);
    GtkWidget *move = gtk_button_new_with_label("Move tab");
    gtk_widget_set_name(move, "move-tab");
    gtk_widget_add_css_class(move, "suggested-action");
    g_signal_connect_object(move, "clicked", G_CALLBACK(move_clicked), page, 0);
    gtk_box_append(GTK_BOX(buttons), move);
    gtk_box_append(box, buttons);
    gtk_window_present(dialog->window);
}

static void changed(SpaceDialog *dialog) {
    SpacePanel *panel = dialog->panel;
    panel->change(panel->data, panel->spaces->active);
}

static void show_rules(SpaceDialog *dialog);

static void delete_rule(GtkButton *button, SpaceDialog *dialog) {
    const char *site = g_object_get_data(G_OBJECT(button), "site");
    g_key_file_remove_key(dialog->panel->state, "space-routes", site, NULL);
    show_rules(dialog);
    changed(dialog);
}

static void show_rules(SpaceDialog *dialog) {
    GtkWidget *row;
    while ((row = gtk_widget_get_first_child(dialog->rules))) gtk_box_remove(GTK_BOX(dialog->rules), row);
    GKeyFile *state = dialog->panel->state;
    g_auto(GStrv) sites = g_key_file_get_keys(state, "space-routes", NULL, NULL);
    if (!sites || !sites[0]) {
        gtk_box_append(GTK_BOX(dialog->rules), description("No site rules yet."));
        return;
    }
    for (guint i = 0; sites[i]; i++) {
        g_autofree char *id = g_key_file_get_string(state, "space-routes", sites[i], NULL);
        Space *space = spaces_find(dialog->panel->spaces, id);
        row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);
        GtkWidget *host = gtk_label_new(sites[i]);
        gtk_label_set_ellipsize(GTK_LABEL(host), PANGO_ELLIPSIZE_MIDDLE);
        gtk_label_set_xalign(GTK_LABEL(host), 0);
        gtk_widget_set_hexpand(host, TRUE);
        gtk_box_append(GTK_BOX(row), host);
        GtkWidget *name = gtk_label_new(space ? space->name : "Missing space");
        gtk_label_set_ellipsize(GTK_LABEL(name), PANGO_ELLIPSIZE_END);
        gtk_label_set_max_width_chars(GTK_LABEL(name), 20);
        gtk_box_append(GTK_BOX(row), name);
        GtkWidget *remove = gtk_button_new_from_icon_name("edit-delete-symbolic");
        gtk_widget_set_tooltip_text(remove, "Remove site rule");
        gtk_button_set_has_frame(GTK_BUTTON(remove), FALSE);
        g_object_set_data_full(G_OBJECT(remove), "site", g_strdup(sites[i]), g_free);
        g_signal_connect(remove, "clicked", G_CALLBACK(delete_rule), dialog);
        gtk_box_append(GTK_BOX(row), remove);
        gtk_box_append(GTK_BOX(dialog->rules), row);
    }
}

static void add_rule(GtkButton *button, SpaceDialog *dialog) {
    (void)button;
    const char *site = gtk_editable_get_text(GTK_EDITABLE(dialog->site));
    if (!space_route_set(dialog->panel->state, site, destination(dialog))) {
        gtk_label_set_text(GTK_LABEL(dialog->message), "Enter a domain or a web address.");
        gtk_widget_set_visible(dialog->message, TRUE);
        return;
    }
    gtk_widget_set_visible(dialog->message, FALSE);
    gtk_editable_set_text(GTK_EDITABLE(dialog->site), "");
    show_rules(dialog);
    changed(dialog);
}

static void routes_enabled(GtkCheckButton *button, SpaceDialog *dialog) {
    g_key_file_set_boolean(dialog->panel->state, "settings", "route-links",
                           gtk_check_button_get_active(button));
    changed(dialog);
}

static void fallback_selected(GtkDropDown *selector, GParamSpec *spec, SpaceDialog *dialog) {
    (void)spec;
    guint i = gtk_drop_down_get_selected(selector);
    if (i == 0 || i > dialog->ids->len)
        g_key_file_remove_key(dialog->panel->state, "settings", "external-space", NULL);
    else
        g_key_file_set_string(dialog->panel->state, "settings", "external-space",
                              g_ptr_array_index(dialog->ids, i - 1));
    changed(dialog);
}

void space_panel_routes(SpacePanel *panel) {
    gtk_menu_button_popdown(GTK_MENU_BUTTON(panel->button));
    SpaceDialog *dialog = dialog_new(panel, "Open links in spaces", FALSE);
    GtkBox *box = GTK_BOX(gtk_window_get_child(dialog->window));
    GtkWidget *enable = gtk_check_button_new_with_label("Open links in their assigned space");
    gtk_widget_set_name(enable, "route-links");
    gtk_check_button_set_active(GTK_CHECK_BUTTON(enable),
        g_key_file_get_boolean(panel->state, "settings", "route-links", NULL));
    g_signal_connect(enable, "toggled", G_CALLBACK(routes_enabled), dialog);
    gtk_box_append(box, enable);
    gtk_box_append(box, description("Applies to web links from other apps and links opened in new "
        "regular tabs. A site rule includes subdomains. More specific rules take priority."));
    GtkWidget *line = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    dialog->site = gtk_entry_new();
    gtk_widget_set_name(dialog->site, "route-site");
    gtk_entry_set_placeholder_text(GTK_ENTRY(dialog->site), "example.org");
    gtk_widget_set_hexpand(dialog->site, TRUE);
    gtk_box_append(GTK_BOX(line), dialog->site);
    gtk_box_append(GTK_BOX(line), dialog->destination);
    GtkWidget *add = gtk_button_new_with_label("Set rule");
    gtk_widget_set_name(add, "set-rule");
    gtk_widget_add_css_class(add, "suggested-action");
    g_signal_connect(add, "clicked", G_CALLBACK(add_rule), dialog);
    gtk_entry_set_activates_default(GTK_ENTRY(dialog->site), TRUE);
    gtk_window_set_default_widget(dialog->window, add);
    gtk_box_append(GTK_BOX(line), add);
    gtk_box_append(box, line);
    gtk_widget_add_css_class(dialog->message, "error");
    gtk_widget_set_visible(dialog->message, FALSE);
    gtk_box_append(box, dialog->message);
    GtkWidget *scroll = gtk_scrolled_window_new();
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroll), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_min_content_height(GTK_SCROLLED_WINDOW(scroll), 140);
    gtk_widget_set_vexpand(scroll, TRUE);
    dialog->rules = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll), dialog->rules);
    gtk_box_append(box, scroll);
    show_rules(dialog);
    GtkWidget *fallback = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    GtkWidget *label = description("Other web links from external apps");
    gtk_widget_set_hexpand(label, TRUE);
    gtk_box_append(GTK_BOX(fallback), label);
    GtkStringList *names = gtk_string_list_new(NULL);
    gtk_string_list_append(names, "Current space");
    guint selected = 0;
    g_autofree char *id = g_key_file_get_string(panel->state, "settings", "external-space", NULL);
    for (guint i = 0; i < panel->spaces->items->len; i++) {
        Space *space = g_ptr_array_index(panel->spaces->items, i);
        gtk_string_list_append(names, space->name);
        if (!g_strcmp0(space->id, id)) selected = i + 1;
    }
    GtkWidget *other = gtk_drop_down_new(G_LIST_MODEL(names), NULL);
    gtk_drop_down_set_selected(GTK_DROP_DOWN(other), selected);
    g_signal_connect(other, "notify::selected", G_CALLBACK(fallback_selected), dialog);
    gtk_box_append(GTK_BOX(fallback), other);
    gtk_box_append(box, fallback);
    gtk_window_present(dialog->window);
}
