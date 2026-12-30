#include "space_panel.h"

static const char *const colors[] = {
    "#888888", "#3584e4", "#26a269", "#e5a50a", "#e66100", "#e01b24", "#9141ac", "#d56199"
};
static const char *const color_names[] = {
    "Grey", "Blue", "Green", "Gold", "Orange", "Red", "Violet", "Pink", NULL
};

typedef struct {
    SpacePanel *panel;
    GtkWindow *window;
    GtkWidget *rows;
    GtkWidget *name;
    GtkWidget *folder;
    GtkWidget *share;
    GtkWidget *color;
    GtkWidget *submit;
    GtkWidget *error;
    GtkWidget *remove;
    char *editing;
} SpaceEditor;

static void editor_free(gpointer data) {
    SpaceEditor *editor = data;
    g_free(editor->editing);
    g_free(editor);
}

/* A different window can delete the space while this dialog is open. */
static Space *button_space(SpacePanel *panel, GtkButton *button) {
    return spaces_find(panel->spaces, g_object_get_data(G_OBJECT(button), "space-id"));
}

static GtkWidget *name_box(const Space *space, int max_width) {
    GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    GtkWidget *dot = gtk_label_new(NULL);
    guint index = space->color < G_N_ELEMENTS(colors) ? space->color : 0;
    g_autofree char *markup = g_strdup_printf("<span foreground=\"%s\">●</span>", colors[index]);
    gtk_label_set_markup(GTK_LABEL(dot), markup);
    gtk_box_append(GTK_BOX(row), dot);
    GtkWidget *name = gtk_label_new(space->name);
    gtk_widget_set_hexpand(name, TRUE);
    gtk_label_set_xalign(GTK_LABEL(name), 0);
    gtk_label_set_ellipsize(GTK_LABEL(name), PANGO_ELLIPSIZE_END);
    gtk_label_set_max_width_chars(GTK_LABEL(name), max_width);
    gtk_box_append(GTK_BOX(row), name);
    return row;
}

static GtkWidget *list_scroll(GtkWidget *rows, int max_height) {
    GtkWidget *scroll = gtk_scrolled_window_new();
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroll), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_propagate_natural_height(GTK_SCROLLED_WINDOW(scroll), TRUE);
    gtk_scrolled_window_set_max_content_height(GTK_SCROLLED_WINDOW(scroll), max_height);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll), rows);
    return scroll;
}

static void select_space(GtkButton *button, SpacePanel *panel) {
    Space *space = button_space(panel, button);
    if (!space) return;
    GtkRoot *root = gtk_widget_get_root(GTK_WIDGET(button));
    if (root == GTK_ROOT(panel->parent))
        gtk_menu_button_popdown(GTK_MENU_BUTTON(panel->button));
    else if (GTK_IS_WINDOW(root))
        gtk_window_destroy(GTK_WINDOW(root));
    panel->change(panel->data, space);
}

static GtkWidget *space_button(SpacePanel *panel, guint index) {
    Space *space = g_ptr_array_index(panel->spaces->items, index);
    GtkWidget *button = gtk_button_new();
    gtk_widget_set_hexpand(button, TRUE);
    gtk_widget_add_css_class(button, "flat");
    GtkWidget *box = name_box(space, 24);
    gtk_button_set_child(GTK_BUTTON(button), box);
    if (space == panel->spaces->active)
        gtk_box_append(GTK_BOX(box), gtk_image_new_from_icon_name("object-select-symbolic"));
    if (index < 9) {
        g_autofree char *shortcut = g_strdup_printf("Ctrl+Alt+%u", index + 1);
        GtkWidget *hint = gtk_label_new(shortcut);
        gtk_widget_add_css_class(hint, "dim-label");
        gtk_box_append(GTK_BOX(box), hint);
    }
    gtk_widget_set_tooltip_text(button, space->name);
    g_object_set_data_full(G_OBJECT(button), "space-id", g_strdup(space->id), g_free);
    g_signal_connect(button, "clicked", G_CALLBACK(select_space), panel);
    return button;
}

static void start_edit(GtkButton *button, SpaceEditor *editor) {
    Space *space = button ? button_space(editor->panel, button) : NULL;
    g_free(editor->editing);
    editor->editing = space ? g_strdup(space->id) : NULL;
    gtk_widget_set_visible(editor->remove, space && editor->panel->spaces->items->len > 1);
    gtk_editable_set_text(GTK_EDITABLE(editor->name), space ? space->name : "");
    gtk_editable_set_text(GTK_EDITABLE(editor->folder),
                          space && space->download_dir ? space->download_dir : "");
    gtk_drop_down_set_selected(GTK_DROP_DOWN(editor->color),
        space && space->color < G_N_ELEMENTS(colors) ? space->color : 0);
    gtk_check_button_set_active(GTK_CHECK_BUTTON(editor->share), space && space->shared);
    gtk_widget_set_sensitive(editor->share, !space);
    gtk_button_set_label(GTK_BUTTON(editor->submit), space ? "Save changes" : "Create space");
    gtk_label_set_text(GTK_LABEL(editor->error), "");
    gtk_widget_grab_focus(editor->name);
}

static void save_space(GtkButton *button, SpaceEditor *editor) {
    (void)button;
    SpacePanel *panel = editor->panel;
    Space *space = spaces_find(panel->spaces, editor->editing);
    if (editor->editing && !space) {
        gtk_label_set_text(GTK_LABEL(editor->error), "This space was removed in another window.");
        return;
    }
    const char *name = gtk_editable_get_text(GTK_EDITABLE(editor->name));
    const char *folder = gtk_editable_get_text(GTK_EDITABLE(editor->folder));
    g_autoptr(GError) error = NULL;
    if (!space) space = spaces_add(panel->spaces, name,
        gtk_check_button_get_active(GTK_CHECK_BUTTON(editor->share)), &error);
    if (!space || !spaces_edit(panel->spaces, space, name, folder, &error)) {
        if (space && !editor->editing) g_ptr_array_remove(panel->spaces->items, space);
        gtk_label_set_text(GTK_LABEL(editor->error), error->message);
        return;
    }
    space->color = gtk_drop_down_get_selected(GTK_DROP_DOWN(editor->color));
    Space *target = editor->editing ? panel->spaces->active : space;
    gtk_window_destroy(editor->window);
    panel->change(panel->data, target);
}

static void render_rows(SpaceEditor *editor);

static void move_space(GtkButton *button, SpaceEditor *editor) {
    Space *space = button_space(editor->panel, button);
    if (!space) return;
    int step = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(button), "step"));
    SpacePanel *panel = editor->panel;
    if (spaces_move(panel->spaces, space, step)) {
        panel->change(panel->data, panel->spaces->active);
        render_rows(editor);
    }
}

static void empty_box(GtkWidget *box) {
    GtkWidget *child;
    while ((child = gtk_widget_get_first_child(box))) gtk_box_remove(GTK_BOX(box), child);
}

static void render_rows(SpaceEditor *editor) {
    empty_box(editor->rows);
    SpacePanel *panel = editor->panel;
    for (guint i = 0; i < panel->spaces->items->len; i++) {
        Space *space = g_ptr_array_index(panel->spaces->items, i);
        GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 3);
        gtk_box_append(GTK_BOX(row), space_button(panel, i));
        const char *icons[] = {"go-up-symbolic", "go-down-symbolic", "document-edit-symbolic"};
        const char *names[] = {"Move up", "Move down", "Edit space"};
        for (int j = 0; j < 3; j++) {
            GtkWidget *button = gtk_button_new_from_icon_name(icons[j]);
            gtk_widget_set_tooltip_text(button, names[j]);
            gtk_widget_add_css_class(button, "flat");
            g_object_set_data_full(G_OBJECT(button), "space-id", g_strdup(space->id), g_free);
            if (j < 2) {
                gtk_widget_set_sensitive(button, j ? i + 1 < panel->spaces->items->len : i > 0);
                g_object_set_data(G_OBJECT(button), "step", GINT_TO_POINTER(j ? 1 : -1));
                g_signal_connect(button, "clicked", G_CALLBACK(move_space), editor);
            } else {
                gtk_widget_set_name(button, "edit-space");
                g_signal_connect(button, "clicked", G_CALLBACK(start_edit), editor);
            }
            gtk_box_append(GTK_BOX(row), button);
        }
        gtk_box_append(GTK_BOX(editor->rows), row);
    }
}

static void confirm_removal(GtkButton *button, SpaceEditor *editor) {
    GtkWindow *dialog = GTK_WINDOW(gtk_widget_get_root(GTK_WIDGET(button)));
    SpacePanel *panel = editor->panel;
    Space *space = spaces_find(panel->spaces, editor->editing);
    g_autoptr(GError) error = NULL;
    if (space && panel->remove(panel->data, space, &error)) {
        gtk_window_destroy(dialog);
        gtk_window_destroy(editor->window);
        return;
    }
    gtk_window_destroy(dialog);
    gtk_label_set_text(GTK_LABEL(editor->error), error ? error->message : "This space can no longer be removed.");
}

static void ask_removal(GtkButton *button, SpaceEditor *editor) {
    (void)button;
    SpacePanel *panel = editor->panel;
    Space *space = spaces_find(panel->spaces, editor->editing);
    Space *next = spaces_after_removal(panel->spaces, space);
    if (!next) return;
    GtkWindow *window = GTK_WINDOW(gtk_window_new());
    gtk_window_set_title(window, "Remove space");
    gtk_window_set_transient_for(window, editor->window);
    gtk_window_set_destroy_with_parent(window, TRUE);
    gtk_window_set_modal(window, TRUE);
    gtk_window_set_default_size(window, 396, -1);
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 14);
    gtk_widget_set_margin_top(box, 18);
    gtk_widget_set_margin_bottom(box, 18);
    gtk_widget_set_margin_start(box, 18);
    gtk_widget_set_margin_end(box, 18);
    gtk_window_set_child(window, box);
    g_autofree char *message = g_strdup_printf(
        "Remove “%s” from all windows? This closes its tabs and pins, including unsaved edits, "
        "and removes its link rules and download history. Downloaded files stay on disk.\n\n"
        "%s Windows showing this space will switch to “%s”.",
        space->name, space->shared ? "Shared sign-ins will be kept." :
        "This space’s separate website data and sign-ins will be cleared.", next->name);
    GtkWidget *label = gtk_label_new(message);
    gtk_label_set_wrap(GTK_LABEL(label), TRUE);
    gtk_label_set_xalign(GTK_LABEL(label), 0);
    gtk_box_append(GTK_BOX(box), label);
    GtkWidget *actions = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_widget_set_halign(actions, GTK_ALIGN_END);
    GtkWidget *cancel = gtk_button_new_with_label("Cancel");
    g_signal_connect_swapped(cancel, "clicked", G_CALLBACK(gtk_window_destroy), window);
    gtk_box_append(GTK_BOX(actions), cancel);
    gtk_window_set_default_widget(window, cancel);
    GtkWidget *remove = gtk_button_new_with_label("Remove space");
    gtk_widget_set_name(remove, "confirm-removal");
    gtk_widget_add_css_class(remove, "destructive-action");
    g_signal_connect(remove, "clicked", G_CALLBACK(confirm_removal), editor);
    gtk_box_append(GTK_BOX(actions), remove);
    gtk_box_append(GTK_BOX(box), actions);
    gtk_window_present(window);
}

void space_panel_manage(SpacePanel *panel) {
    gtk_menu_button_popdown(GTK_MENU_BUTTON(panel->button));
    SpaceEditor *editor = g_new0(SpaceEditor, 1);
    editor->panel = panel;
    GtkWindow *window = GTK_WINDOW(gtk_window_new());
    editor->window = window;
    g_object_set_data_full(G_OBJECT(window), "editor", editor, editor_free);
    gtk_window_set_title(window, "Spaces");
    gtk_window_set_transient_for(window, panel->parent);
    gtk_window_set_destroy_with_parent(window, TRUE);
    gtk_window_set_modal(window, TRUE);
    gtk_window_set_default_size(window, 490, -1);
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 10);
    gtk_widget_set_margin_start(box, 18);
    gtk_widget_set_margin_end(box, 18);
    gtk_widget_set_margin_top(box, 16);
    gtk_widget_set_margin_bottom(box, 16);
    gtk_window_set_child(window, box);
    GtkWidget *intro = gtk_label_new("Each space has its own tabs. History, bookmarks, passwords and settings belong to this profile.");
    gtk_label_set_wrap(GTK_LABEL(intro), TRUE);
    gtk_label_set_xalign(GTK_LABEL(intro), 0);
    gtk_box_append(GTK_BOX(box), intro);
    editor->rows = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
    render_rows(editor);
    gtk_box_append(GTK_BOX(box), list_scroll(editor->rows, 210));
    gtk_box_append(GTK_BOX(box), gtk_separator_new(GTK_ORIENTATION_HORIZONTAL));
    GtkWidget *line = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    editor->name = gtk_entry_new();
    gtk_entry_set_placeholder_text(GTK_ENTRY(editor->name), "Space name");
    gtk_entry_set_max_length(GTK_ENTRY(editor->name), 40);
    gtk_widget_set_hexpand(editor->name, TRUE);
    gtk_entry_set_activates_default(GTK_ENTRY(editor->name), TRUE);
    gtk_box_append(GTK_BOX(line), editor->name);
    editor->color = gtk_drop_down_new_from_strings(color_names);
    gtk_widget_set_tooltip_text(editor->color, "Space color");
    gtk_box_append(GTK_BOX(line), editor->color);
    gtk_box_append(GTK_BOX(box), line);
    editor->folder = gtk_entry_new();
    gtk_entry_set_placeholder_text(GTK_ENTRY(editor->folder), "Downloads folder (optional full path)");
    gtk_box_append(GTK_BOX(box), editor->folder);
    editor->share = gtk_check_button_new_with_label("Share profile sign-ins");
    gtk_box_append(GTK_BOX(box), editor->share);
    editor->error = gtk_label_new("");
    gtk_label_set_wrap(GTK_LABEL(editor->error), TRUE);
    gtk_widget_add_css_class(editor->error, "error");
    gtk_box_append(GTK_BOX(box), editor->error);
    GtkWidget *buttons = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    gtk_widget_set_halign(buttons, GTK_ALIGN_END);
    editor->remove = gtk_button_new_with_label("Remove space…");
    gtk_widget_set_name(editor->remove, "remove-space");
    gtk_widget_add_css_class(editor->remove, "destructive-action");
    g_signal_connect(editor->remove, "clicked", G_CALLBACK(ask_removal), editor);
    gtk_box_append(GTK_BOX(buttons), editor->remove);
    GtkWidget *reset = gtk_button_new_with_label("New space");
    g_signal_connect(reset, "clicked", G_CALLBACK(start_edit), editor);
    gtk_box_append(GTK_BOX(buttons), reset);
    editor->submit = gtk_button_new();
    gtk_widget_add_css_class(editor->submit, "suggested-action");
    g_signal_connect(editor->submit, "clicked", G_CALLBACK(save_space), editor);
    gtk_window_set_default_widget(window, editor->submit);
    gtk_box_append(GTK_BOX(buttons), editor->submit);
    gtk_box_append(GTK_BOX(box), buttons);
    start_edit(NULL, editor);
    gtk_window_present(window);
}

void space_panel_update(SpacePanel *panel) {
    gtk_widget_set_visible(panel->button, panel->spaces->items->len > 1);
    gtk_menu_button_set_always_show_arrow(GTK_MENU_BUTTON(panel->button), !panel->compact);
    if (panel->compact) gtk_menu_button_set_icon_name(GTK_MENU_BUTTON(panel->button), "view-grid-symbolic");
    else gtk_menu_button_set_child(GTK_MENU_BUTTON(panel->button), name_box(panel->spaces->active, 14));
    gtk_widget_set_tooltip_text(panel->button, panel->spaces->active->name);
    empty_box(panel->popup);
    for (guint i = 0; i < panel->spaces->items->len; i++)
        gtk_box_append(GTK_BOX(panel->popup), space_button(panel, i));
    gtk_box_append(GTK_BOX(panel->popup), gtk_separator_new(GTK_ORIENTATION_HORIZONTAL));
    GtkWidget *routes = gtk_button_new_with_label("Open links in spaces…");
    gtk_widget_add_css_class(routes, "flat");
    g_signal_connect_swapped(routes, "clicked", G_CALLBACK(space_panel_routes), panel);
    gtk_box_append(GTK_BOX(panel->popup), routes);
    GtkWidget *manage = gtk_button_new_with_label("Manage spaces…");
    gtk_widget_add_css_class(manage, "flat");
    g_signal_connect_swapped(manage, "clicked", G_CALLBACK(space_panel_manage), panel);
    gtk_box_append(GTK_BOX(panel->popup), manage);
}

void space_panel_init(SpacePanel *panel, GtkWindow *parent, Spaces *spaces, GKeyFile *state,
                      SpaceChanged change, SpaceRemove remove, gpointer data) {
    panel->parent = parent;
    panel->spaces = spaces;
    panel->state = state;
    panel->change = change;
    panel->remove = remove;
    panel->data = data;
    panel->button = gtk_menu_button_new();
    gtk_menu_button_set_has_frame(GTK_MENU_BUTTON(panel->button), FALSE);
    gtk_menu_button_set_always_show_arrow(GTK_MENU_BUTTON(panel->button), TRUE);
    GtkWidget *popover = gtk_popover_new();
    panel->popup = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
    gtk_popover_set_child(GTK_POPOVER(popover), list_scroll(panel->popup, 420));
    gtk_menu_button_set_popover(GTK_MENU_BUTTON(panel->button), popover);
    space_panel_update(panel);
}
