#include "home_page.h"
#include "home_tiles.h"

typedef struct {
    HomePage *home;
    char *source;
    GtkWidget *url;
    GtkWidget *name;
    GtkWidget *error;
    GtkWindow *window;
} TileEditor;

static void free_editor(gpointer data) {
    TileEditor *editor = data;
    g_free(editor->source);
    g_free(editor);
}

static void render_tiles(HomePage *home);

static void editor_done(TileEditor *editor) {
    HomePage *home = editor->home;
    gtk_window_destroy(editor->window);
    home->save(home->data);
}

static void submit_tile(GtkButton *button, TileEditor *editor) {
    (void)button;
    if (editor->home->private_tab) return;
    g_autoptr(GError) error = NULL;
    if (!home_tile_save(editor->home->state, editor->source,
            gtk_editable_get_text(GTK_EDITABLE(editor->url)),
            gtk_editable_get_text(GTK_EDITABLE(editor->name)), &error)) {
        gtk_label_set_text(GTK_LABEL(editor->error), error->message);
        return;
    }
    editor_done(editor);
}

static void change_tile(GtkButton *button, TileEditor *editor) {
    if (editor->home->private_tab) return;
    int step = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(button), "step"));
    if (step) home_tile_move(editor->home->state, editor->source, step);
    else home_tile_remove(editor->home->state, editor->source);
    editor_done(editor);
}

static void edit_tile(GtkButton *button, HomePage *home) {
    if (home->private_tab) return;
    const char *source = g_object_get_data(G_OBJECT(button), "source");
    TileEditor *editor = g_new0(TileEditor, 1);
    editor->home = home;
    editor->source = g_strdup(source);
    GtkWindow *window = GTK_WINDOW(gtk_window_new());
    editor->window = window;
    g_object_set_data_full(G_OBJECT(window), "tile-editor", editor, free_editor);
    gtk_window_set_transient_for(window, home->parent);
    gtk_window_set_destroy_with_parent(window, TRUE);
    gtk_window_set_modal(window, TRUE);
    gtk_window_set_title(window, source ? "Edit site" : "Add site");
    gtk_window_set_default_size(window, 400, -1);
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 12);
    gtk_widget_set_margin_start(box, 18);
    gtk_widget_set_margin_end(box, 18);
    gtk_widget_set_margin_top(box, 16);
    gtk_widget_set_margin_bottom(box, 16);
    gtk_window_set_child(window, box);
    gtk_box_append(GTK_BOX(box), gtk_label_new("Sites are bookmarks in your Home folder."));
    editor->url = gtk_entry_new();
    gtk_entry_set_placeholder_text(GTK_ENTRY(editor->url), "Website address");
    gtk_entry_set_activates_default(GTK_ENTRY(editor->url), TRUE);
    gtk_box_append(GTK_BOX(box), editor->url);
    editor->name = gtk_entry_new();
    gtk_entry_set_placeholder_text(GTK_ENTRY(editor->name), "Name (optional)");
    gtk_entry_set_max_length(GTK_ENTRY(editor->name), HOME_TILE_NAME_LIMIT);
    gtk_entry_set_activates_default(GTK_ENTRY(editor->name), TRUE);
    gtk_box_append(GTK_BOX(box), editor->name);
    editor->error = gtk_label_new("");
    gtk_label_set_wrap(GTK_LABEL(editor->error), TRUE);
    gtk_widget_add_css_class(editor->error, "error");
    gtk_box_append(GTK_BOX(box), editor->error);
    GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    if (source) {
        gtk_editable_set_text(GTK_EDITABLE(editor->url), source);
        gtk_editable_set_text(GTK_EDITABLE(editor->name), g_object_get_data(G_OBJECT(button), "name"));
        const char *icons[] = {"go-previous-symbolic", "go-next-symbolic", "user-trash-symbolic"};
        const char *tips[] = {"Move earlier", "Move later", "Remove from Home"};
        const int steps[] = {-1, 1, 0};
        for (guint i = 0; i < 3; i++) {
            GtkWidget *action = gtk_button_new_from_icon_name(icons[i]);
            gtk_widget_set_tooltip_text(action, tips[i]);
            if (i == 0 && g_object_get_data(G_OBJECT(button), "first")) gtk_widget_set_sensitive(action, FALSE);
            if (i == 1 && g_object_get_data(G_OBJECT(button), "last")) gtk_widget_set_sensitive(action, FALSE);
            if (i == 2) gtk_widget_add_css_class(action, "destructive-action");
            g_object_set_data(G_OBJECT(action), "step", GINT_TO_POINTER(steps[i]));
            g_signal_connect(action, "clicked", G_CALLBACK(change_tile), editor);
            gtk_box_append(GTK_BOX(row), action);
        }
    }
    GtkWidget *save = gtk_button_new_with_label(source ? "Save" : "Add");
    gtk_widget_set_hexpand(save, TRUE);
    gtk_widget_set_halign(save, GTK_ALIGN_END);
    gtk_widget_add_css_class(save, "suggested-action");
    g_signal_connect(save, "clicked", G_CALLBACK(submit_tile), editor);
    gtk_window_set_default_widget(window, save);
    gtk_box_append(GTK_BOX(row), save);
    gtk_box_append(GTK_BOX(box), row);
    gtk_window_present(window);
}

static void icon_ready(GObject *source, GAsyncResult *result, gpointer data) {
    g_autoptr(GtkWidget) stack = data;
    g_autoptr(GdkTexture) texture = webkit_favicon_database_get_favicon_finish(
        WEBKIT_FAVICON_DATABASE(source), result, NULL);
    if (!texture || !gtk_widget_get_parent(stack)) return;
    GtkWidget *image = gtk_image_new_from_paintable(GDK_PAINTABLE(texture));
    gtk_image_set_pixel_size(GTK_IMAGE(image), 24);
    gtk_stack_add_child(GTK_STACK(stack), image);
    gtk_stack_set_visible_child(GTK_STACK(stack), image);
}

static void open_tile(GtkButton *button, HomePage *home) {
    const char *uri = g_object_get_data(G_OBJECT(button), "address");
    home->navigate(home->data, uri);
}

static GtkWidget *tile_widget(HomePage *home, HomeTile *tile, gboolean first, gboolean last) {
    GtkWidget *overlay = gtk_overlay_new();
    GtkWidget *button = gtk_button_new();
    gtk_widget_add_css_class(button, "home-tile");
    GtkWidget *content = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_button_set_child(GTK_BUTTON(button), content);
    gtk_overlay_set_child(GTK_OVERLAY(overlay), button);
    GtkWidget *stack = gtk_stack_new();
    gtk_widget_set_halign(stack, GTK_ALIGN_CENTER);
    gtk_widget_add_css_class(stack, "site-icon");
    if (tile) {
        g_autofree char *letter = g_utf8_substring(tile->name, 0, 1);
        g_autofree char *upper = g_utf8_strup(letter, -1);
        gtk_stack_add_child(GTK_STACK(stack), gtk_label_new(upper));
    } else {
        GtkWidget *add = gtk_image_new_from_icon_name("list-add-symbolic");
        gtk_image_set_pixel_size(GTK_IMAGE(add), 22);
        gtk_stack_add_child(GTK_STACK(stack), add);
    }
    gtk_box_append(GTK_BOX(content), stack);
    GtkWidget *label = gtk_label_new(tile ? tile->name : "Add site");
    gtk_label_set_max_width_chars(GTK_LABEL(label), 11);
    gtk_label_set_ellipsize(GTK_LABEL(label), PANGO_ELLIPSIZE_END);
    gtk_box_append(GTK_BOX(content), label);
    if (!tile) {
        g_signal_connect(button, "clicked", G_CALLBACK(edit_tile), home);
        return overlay;
    }
    gtk_widget_set_tooltip_text(button, tile->uri);
    g_object_set_data_full(G_OBJECT(button), "address", g_strdup(tile->uri), g_free);
    g_signal_connect(button, "clicked", G_CALLBACK(open_tile), home);
    /* A favicon lookup uses only WebKit's existing local cache. */
    if (home->icons) webkit_favicon_database_get_favicon(home->icons, tile->uri, NULL,
                                                          icon_ready, g_object_ref(stack));
    if (!home->private_tab) {
        GtkWidget *edit = gtk_button_new_from_icon_name("view-more-symbolic");
        gtk_widget_set_halign(edit, GTK_ALIGN_END);
        gtk_widget_set_valign(edit, GTK_ALIGN_START);
        gtk_widget_set_tooltip_text(edit, "Edit, reorder or remove site");
        gtk_widget_add_css_class(edit, "tile-edit");
        gtk_widget_add_css_class(edit, "flat");
        g_object_set_data_full(G_OBJECT(edit), "source", g_strdup(tile->source), g_free);
        g_object_set_data_full(G_OBJECT(edit), "name", g_strdup(tile->name), g_free);
        g_object_set_data(G_OBJECT(edit), "first", GINT_TO_POINTER(first));
        g_object_set_data(G_OBJECT(edit), "last", GINT_TO_POINTER(last));
        g_signal_connect(edit, "clicked", G_CALLBACK(edit_tile), home);
        gtk_overlay_add_overlay(GTK_OVERLAY(overlay), edit);
    }
    return overlay;
}

static void render_tiles(HomePage *home) {
    GtkWidget *child;
    while ((child = gtk_widget_get_first_child(home->tiles)))
        gtk_flow_box_remove(GTK_FLOW_BOX(home->tiles), child);
    gboolean show = g_key_file_get_boolean(home->state, "home", "tiles", NULL);
    gtk_widget_set_visible(home->tiles, show);
    if (!show) return;
    g_autoptr(GPtrArray) tiles = home_tiles_read(home->state);
    for (guint i = 0; i < tiles->len; i++)
        gtk_flow_box_append(GTK_FLOW_BOX(home->tiles), tile_widget(home,
            g_ptr_array_index(tiles, i), i == 0, i + 1 == tiles->len));
    guint count = tiles->len;
    if (!home->private_tab && count < HOME_TILE_LIMIT) {
        gtk_flow_box_append(GTK_FLOW_BOX(home->tiles), tile_widget(home, NULL, FALSE, FALSE));
        count++;
    }
    gtk_flow_box_set_max_children_per_line(GTK_FLOW_BOX(home->tiles), MAX(1, MIN(count, 6)));
}

static void enter_address(GtkEntry *entry, HomePage *home) {
    g_autofree char *text = g_strdup(gtk_editable_get_text(GTK_EDITABLE(entry)));
    if (*g_strstrip(text)) home->navigate(home->data, text);
}

static char *read_color(HomePage *home, const char *key, const char *fallback) {
    g_autofree char *text = g_key_file_get_string(home->state, "home", key, NULL);
    GdkRGBA rgba;
    if (!text || !gdk_rgba_parse(&rgba, text)) gdk_rgba_parse(&rgba, fallback);
    return gdk_rgba_to_string(&rgba);
}

void home_page_apply(HomePage *home) {
    guint mode = g_key_file_get_integer(home->state, "home", "mode", NULL);
    guint size = g_key_file_get_integer(home->state, "home", "size", NULL);
    gboolean upper = g_key_file_get_boolean(home->state, "home", "upper", NULL);
    int angle = g_key_file_has_key(home->state, "home", "angle", NULL)
        ? g_key_file_get_integer(home->state, "home", "angle", NULL) : 150;
    int intensity = g_key_file_has_key(home->state, "home", "intensity", NULL)
        ? g_key_file_get_integer(home->state, "home", "intensity", NULL) : 100;
    g_autofree char *solid = read_color(home, "solid", "#E8DFD0");
    g_autofree char *first = read_color(home, "start", "#E9B8A0");
    g_autofree char *last = read_color(home, "end", "#8E86B8");
    g_autofree char *gradient = g_strdup_printf("linear-gradient(%ddeg, %s, %s)",
        CLAMP(angle, 0, 360), first, last);
    g_autofree char *css = g_strdup_printf(
        ".home-root { background: @theme_bg_color; }"
        ".home-bg { background: %s; }"
        ".home-root entry { padding: 10px 16px; font-size: %d%%; border-radius: 16px;"
        " background-color: alpha(@theme_base_color,0.93); color: @theme_text_color; }"
        ".home-root flowboxchild { padding: 3px; }"
        ".home-root .home-tile { background: alpha(@theme_bg_color,0.82); color: @theme_fg_color;"
        " border-radius: 14px; border: 0; padding: 14px 8px 10px; min-width: 86px; }"
        ".home-root .home-tile:hover { background: @theme_bg_color; }"
        ".home-root .site-icon { font-size: 1.35em; font-weight: bold; min-width: 32px; min-height: 32px; }"
        ".home-root .tile-edit { padding: 3px; min-width: 18px; min-height: 18px; }"
        ".home-root flowboxchild:not(:hover):not(:focus-within) .tile-edit { opacity: 0; }",
        mode == 1 ? solid : mode == 2 ? gradient : "transparent",
        size == 1 ? 95 : size == 2 ? 135 : 110);
    gtk_css_provider_load_from_string(home->style, css);
    gtk_widget_set_opacity(home->background, CLAMP(intensity, 0, 100) / 100.0);
    gtk_widget_set_valign(home->content, upper ? GTK_ALIGN_START : GTK_ALIGN_CENTER);
    gtk_widget_set_margin_top(home->content, upper ? 80 : 20);
    gtk_picture_set_paintable(GTK_PICTURE(home->background), NULL);
    if (mode == 3 && g_file_test(home->image_path, G_FILE_TEST_IS_REGULAR))
        gtk_picture_set_filename(GTK_PICTURE(home->background), home->image_path);
    home->active = (mode > 0 && mode <= 3) || g_key_file_get_boolean(home->state, "home", "tiles", NULL)
        || g_key_file_get_boolean(home->state, "home", "field", NULL);
}

void home_page_present(HomePage *home, gboolean blank, gboolean private_tab,
                       WebKitFaviconDatabase *icons) {
    home->private_tab = private_tab;
    g_set_object(&home->icons, icons);
    gtk_widget_set_visible(home->root, home->active && blank);
    gtk_widget_set_visible(home->customize, !private_tab);
    gtk_editable_set_text(GTK_EDITABLE(home->field), "");
    if (home->active && blank) render_tiles(home);
}

void home_page_init(HomePage *home, GtkWindow *parent, GKeyFile *state, const char *data_dir,
                    void (*navigate)(gpointer, const char *), void (*save)(gpointer), gpointer data) {
    home->state = state;
    home->parent = parent;
    home->data = data;
    home->navigate = navigate;
    home->save = save;
    home->image_path = g_build_filename(data_dir, "home-background.png", NULL);
    home->root = gtk_overlay_new();
    gtk_widget_add_css_class(home->root, "home-root");
    gtk_widget_set_visible(home->root, FALSE);
    home->style = gtk_css_provider_new();
    gtk_style_context_add_provider_for_display(gtk_widget_get_display(home->root),
        GTK_STYLE_PROVIDER(home->style), GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    home->background = gtk_picture_new();
    gtk_widget_add_css_class(home->background, "home-bg");
    gtk_picture_set_content_fit(GTK_PICTURE(home->background), GTK_CONTENT_FIT_COVER);
    gtk_picture_set_can_shrink(GTK_PICTURE(home->background), TRUE);
    gtk_overlay_set_child(GTK_OVERLAY(home->root), home->background);

    GtkWidget *scroll = gtk_scrolled_window_new();
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroll), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_overlay_add_overlay(GTK_OVERLAY(home->root), scroll);
    home->content = gtk_box_new(GTK_ORIENTATION_VERTICAL, 18);
    gtk_widget_set_halign(home->content, GTK_ALIGN_CENTER);
    gtk_widget_set_margin_start(home->content, 20);
    gtk_widget_set_margin_end(home->content, 20);
    gtk_widget_set_margin_bottom(home->content, 20);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll), home->content);
    home->field = gtk_entry_new();
    gtk_entry_set_placeholder_text(GTK_ENTRY(home->field), "Search or enter address");
    gtk_entry_set_icon_from_icon_name(GTK_ENTRY(home->field), GTK_ENTRY_ICON_PRIMARY, "system-search-symbolic");
    gtk_editable_set_width_chars(GTK_EDITABLE(home->field), 36);
    gtk_editable_set_max_width_chars(GTK_EDITABLE(home->field), 54);
    g_signal_connect(home->field, "activate", G_CALLBACK(enter_address), home);
    gtk_box_append(GTK_BOX(home->content), home->field);
    home->tiles = gtk_flow_box_new();
    gtk_widget_set_halign(home->tiles, GTK_ALIGN_CENTER);
    gtk_flow_box_set_homogeneous(GTK_FLOW_BOX(home->tiles), TRUE);
    gtk_flow_box_set_selection_mode(GTK_FLOW_BOX(home->tiles), GTK_SELECTION_NONE);
    gtk_flow_box_set_min_children_per_line(GTK_FLOW_BOX(home->tiles), 1);
    gtk_flow_box_set_max_children_per_line(GTK_FLOW_BOX(home->tiles), 6);
    gtk_box_append(GTK_BOX(home->content), home->tiles);
    home->customize = gtk_button_new_from_icon_name("preferences-system-symbolic");
    gtk_widget_set_tooltip_text(home->customize, "Customize new tabs");
    gtk_widget_set_halign(home->customize, GTK_ALIGN_END);
    gtk_widget_set_valign(home->customize, GTK_ALIGN_END);
    gtk_widget_set_margin_end(home->customize, 14);
    gtk_widget_set_margin_bottom(home->customize, 14);
    gtk_overlay_add_overlay(GTK_OVERLAY(home->root), home->customize);
    g_signal_connect_swapped(home->customize, "clicked", G_CALLBACK(home_settings_show), home);
    home_page_apply(home);
}

void home_page_clear(HomePage *home) {
    g_free(home->image_path);
    g_clear_object(&home->icons);
    if (home->style && gdk_display_get_default())
        gtk_style_context_remove_provider_for_display(gdk_display_get_default(), GTK_STYLE_PROVIDER(home->style));
    g_clear_object(&home->style);
}
