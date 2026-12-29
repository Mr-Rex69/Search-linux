#include "home_page.h"

#include <glib/gstdio.h>

typedef struct {
    HomePage *home;
    GtkWindow *window;
    GtkWidget *mode;
    GtkWidget *solid;
    GtkWidget *start;
    GtkWidget *end;
    GtkWidget *angle;
    GtkWidget *intensity;
    GtkWidget *field;
    GtkWidget *upper;
    GtkWidget *size;
    GtkWidget *tiles;
    GtkWidget *error;
    GtkWidget *choose;
    GtkWidget *save;
    GtkWidget *options[4];
    GBytes *image;
} HomeEditor;

static const struct {
    const char *name;
    const char *start;
    const char *end;
    int angle;
} presets[] = {
    {"Dusk",  "#E9B8A0", "#8E86B8", 150},
    {"Sea",   "#BFE0DC", "#5E8FA8", 160},
    {"Peach", "#FBE0C8", "#F0A58F", 135},
    {"Mint",  "#DDF0DC", "#8FC7AA", 140},
    {"Mono",  "#F1EFEB", "#B9B5AE",  90}
};

static void editor_free(gpointer data) {
    HomeEditor *editor = data;
    g_clear_pointer(&editor->image, g_bytes_unref);
    g_free(editor);
}

static void set_color(GtkWidget *button, const char *value, const char *fallback) {
    GdkRGBA color;
    if (!value || !gdk_rgba_parse(&color, value)) gdk_rgba_parse(&color, fallback);
    gtk_color_dialog_button_set_rgba(GTK_COLOR_DIALOG_BUTTON(button), &color);
}

static GtkWidget *color_button(HomeEditor *editor, const char *key, const char *fallback) {
    GtkColorDialog *picker = gtk_color_dialog_new();
    gtk_color_dialog_set_with_alpha(picker, FALSE);
    GtkWidget *button = gtk_color_dialog_button_new(picker);
    g_autofree char *value = g_key_file_get_string(editor->home->state, "home", key, NULL);
    set_color(button, value, fallback);
    return button;
}

static void save_color(GKeyFile *state, const char *key, GtkWidget *button) {
    const GdkRGBA *color = gtk_color_dialog_button_get_rgba(GTK_COLOR_DIALOG_BUTTON(button));
    g_autofree char *value = gdk_rgba_to_string(color);
    g_key_file_set_string(state, "home", key, value);
}

static void choose_preset(GtkButton *button, HomeEditor *editor) {
    guint i = GPOINTER_TO_UINT(g_object_get_data(G_OBJECT(button), "preset"));
    set_color(editor->start, presets[i].start, "#E9B8A0");
    set_color(editor->end, presets[i].end, "#8E86B8");
    gtk_range_set_value(GTK_RANGE(editor->angle), presets[i].angle);
}

static void selected_mode(GtkDropDown *mode, GParamSpec *pspec, HomeEditor *editor) {
    (void)pspec;
    guint selected = gtk_drop_down_get_selected(mode);
    for (guint i = 1; i < G_N_ELEMENTS(editor->options); i++)
        gtk_widget_set_visible(editor->options[i], selected == i);
    gtk_widget_set_visible(gtk_widget_get_parent(editor->intensity), selected != 0);
}

/* Bound decoding work and store one local, orientation-correct copy. Avoid
 * decoding a full-size photo with every newly opened tab. */
static void read_photo(GTask *task, gpointer source, gpointer data, GCancellable *cancel) {
    (void)source;
    (void)cancel;
    const char *path = data;
    int w = 0, h = 0;
    GStatBuf st;
    if (g_stat(path, &st) || !S_ISREG(st.st_mode) || st.st_size > 32 * 1024 * 1024 ||
        !gdk_pixbuf_get_file_info(path, &w, &h) || w < 1 || h < 1 || (gint64)w * h > 50000000) {
        g_task_return_new_error(task, G_IO_ERROR, G_IO_ERROR_INVALID_DATA,
            "Choose a local image up to 32 MB and 50 megapixels.");
        return;
    }
    g_autoptr(GError) error = NULL;
    g_autoptr(GdkPixbuf) decoded = gdk_pixbuf_new_from_file_at_scale(path, MIN(w, 2560), MIN(h, 2560),
                                                                    TRUE, &error);
    if (!decoded) {
        g_task_return_error(task, g_steal_pointer(&error));
        return;
    }
    g_autoptr(GdkPixbuf) photo = gdk_pixbuf_apply_embedded_orientation(decoded);
    char *pixels = NULL;
    gsize length = 0;
    if (!gdk_pixbuf_save_to_buffer(photo, &pixels, &length, "png", &error, "compression", "2", NULL)) {
        g_task_return_error(task, g_steal_pointer(&error));
        return;
    }
    g_task_return_pointer(task, g_bytes_new_take(pixels, length), (GDestroyNotify)g_bytes_unref);
}

static void photo_ready(GObject *window, GAsyncResult *result, gpointer data) {
    (void)data;
    if (!gtk_widget_get_visible(GTK_WIDGET(window))) return;
    HomeEditor *editor = g_object_get_data(window, "home-editor");
    g_autoptr(GError) error = NULL;
    GBytes *image = g_task_propagate_pointer(G_TASK(result), &error);
    if (image) {
        g_clear_pointer(&editor->image, g_bytes_unref);
        editor->image = image;
        gtk_button_set_label(GTK_BUTTON(editor->choose), "Change selected image…");
        gtk_label_set_text(GTK_LABEL(editor->error), "");
    } else gtk_label_set_text(GTK_LABEL(editor->error), error->message);
    gtk_widget_set_sensitive(editor->save, TRUE);
    gtk_widget_set_sensitive(editor->choose, TRUE);
}

static void photo_chosen(GObject *source, GAsyncResult *result, gpointer data) {
    g_autoptr(GtkWindow) window = data;
    g_autoptr(GFile) file = gtk_file_dialog_open_finish(GTK_FILE_DIALOG(source), result, NULL);
    if (!file || !gtk_widget_get_visible(GTK_WIDGET(window))) return;
    HomeEditor *editor = g_object_get_data(G_OBJECT(window), "home-editor");
    char *path = g_file_get_path(file);
    if (!path) {
        gtk_label_set_text(GTK_LABEL(editor->error), "Choose an image on this device.");
        return;
    }
    gtk_widget_set_sensitive(editor->save, FALSE);
    gtk_widget_set_sensitive(editor->choose, FALSE);
    g_autoptr(GTask) task = g_task_new(window, NULL, photo_ready, NULL);
    g_task_set_task_data(task, path, g_free);
    g_task_set_priority(task, G_PRIORITY_LOW);
    g_task_run_in_thread(task, read_photo);
}

static void choose_photo(GtkButton *button, HomeEditor *editor) {
    (void)button;
    g_autoptr(GtkFileDialog) dialog = gtk_file_dialog_new();
    gtk_file_dialog_set_title(dialog, "New tab background");
    g_autoptr(GtkFileFilter) filter = gtk_file_filter_new();
    gtk_file_filter_set_name(filter, "Images");
    gtk_file_filter_add_mime_type(filter, "image/jpeg");
    gtk_file_filter_add_mime_type(filter, "image/png");
    gtk_file_filter_add_mime_type(filter, "image/webp");
    gtk_file_dialog_set_default_filter(dialog, filter);
    gtk_file_dialog_open(dialog, editor->window, NULL, photo_chosen, g_object_ref(editor->window));
}

static void apply_settings(GtkButton *button, HomeEditor *editor) {
    (void)button;
    HomePage *home = editor->home;
    GKeyFile *state = home->state;
    guint mode = gtk_drop_down_get_selected(GTK_DROP_DOWN(editor->mode));
    if (mode == 3) {
        if (editor->image) {
            gsize size;
            const char *bytes = g_bytes_get_data(editor->image, &size);
            g_autoptr(GError) error = NULL;
            if (!g_file_set_contents_full(home->image_path, bytes, size, G_FILE_SET_CONTENTS_CONSISTENT,
                                          0600, &error)) {
                gtk_label_set_text(GTK_LABEL(editor->error), error->message);
                return;
            }
        } else if (!g_file_test(home->image_path, G_FILE_TEST_IS_REGULAR)) {
            gtk_label_set_text(GTK_LABEL(editor->error), "Choose an image first.");
            return;
        }
    }
    g_key_file_set_integer(state, "home", "mode", mode);
    g_key_file_set_integer(state, "home", "size", gtk_drop_down_get_selected(GTK_DROP_DOWN(editor->size)));
    g_key_file_set_boolean(state, "home", "tiles", gtk_check_button_get_active(GTK_CHECK_BUTTON(editor->tiles)));
    g_key_file_set_boolean(state, "home", "field", gtk_check_button_get_active(GTK_CHECK_BUTTON(editor->field)));
    g_key_file_set_boolean(state, "home", "upper", gtk_check_button_get_active(GTK_CHECK_BUTTON(editor->upper)));
    g_key_file_set_integer(state, "home", "angle", gtk_range_get_value(GTK_RANGE(editor->angle)));
    g_key_file_set_integer(state, "home", "intensity", gtk_range_get_value(GTK_RANGE(editor->intensity)));
    save_color(state, "solid", editor->solid);
    save_color(state, "start", editor->start);
    save_color(state, "end", editor->end);
    gtk_window_destroy(editor->window);
    home_page_apply(home);
    home->save(home->data);
}

static GtkWidget *line(const char *label, GtkWidget *control) {
    GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);
    GtkWidget *caption = gtk_label_new(label);
    gtk_label_set_xalign(GTK_LABEL(caption), 0);
    gtk_widget_set_hexpand(caption, TRUE);
    gtk_box_append(GTK_BOX(row), caption);
    gtk_box_append(GTK_BOX(row), control);
    return row;
}

static GtkWidget *slider(HomeEditor *editor, const char *key, int fallback, int limit) {
    GKeyFile *state = editor->home->state;
    int value = g_key_file_has_key(state, "home", key, NULL)
        ? g_key_file_get_integer(state, "home", key, NULL) : fallback;
    GtkWidget *range = gtk_scale_new_with_range(GTK_ORIENTATION_HORIZONTAL, 0, limit, 1);
    gtk_widget_set_size_request(range, 210, -1);
    gtk_range_set_value(GTK_RANGE(range), value);
    gtk_scale_set_draw_value(GTK_SCALE(range), TRUE);
    gtk_scale_set_value_pos(GTK_SCALE(range), GTK_POS_RIGHT);
    return range;
}

static GtkWidget *toggle(HomeEditor *editor, const char *key, const char *label) {
    GtkWidget *check = gtk_check_button_new_with_label(label);
    gtk_check_button_set_active(GTK_CHECK_BUTTON(check),
        g_key_file_get_boolean(editor->home->state, "home", key, NULL));
    return check;
}

void home_settings_show(HomePage *home) {
    HomeEditor *editor = g_new0(HomeEditor, 1);
    editor->home = home;
    GtkWindow *window = GTK_WINDOW(gtk_window_new());
    editor->window = window;
    g_object_set_data_full(G_OBJECT(window), "home-editor", editor, editor_free);
    gtk_window_set_title(window, "New tab appearance");
    gtk_window_set_default_size(window, 460, -1);
    gtk_window_set_modal(window, TRUE);
    gtk_window_set_transient_for(window, home->parent);
    gtk_window_set_destroy_with_parent(window, TRUE);
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 12);
    gtk_widget_set_margin_top(box, 18);
    gtk_widget_set_margin_bottom(box, 18);
    gtk_widget_set_margin_start(box, 18);
    gtk_widget_set_margin_end(box, 18);
    gtk_window_set_child(window, box);
    const char *modes[] = {"Off", "Solid color", "Gradient", "Image", NULL};
    editor->mode = gtk_drop_down_new_from_strings(modes);
    guint mode = g_key_file_get_integer(home->state, "home", "mode", NULL);
    gtk_drop_down_set_selected(GTK_DROP_DOWN(editor->mode), mode < 4 ? mode : 0);
    gtk_box_append(GTK_BOX(box), line("Background", editor->mode));
    editor->solid = color_button(editor, "solid", "#E8DFD0");
    editor->options[1] = line("Color", editor->solid);
    gtk_box_append(GTK_BOX(box), editor->options[1]);
    GtkWidget *gradient = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    editor->options[2] = gradient;
    GtkWidget *buttons = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
    gtk_box_set_homogeneous(GTK_BOX(buttons), TRUE);
    for (guint i = 0; i < G_N_ELEMENTS(presets); i++) {
        GtkWidget *preset = gtk_button_new_with_label(presets[i].name);
        g_object_set_data(G_OBJECT(preset), "preset", GUINT_TO_POINTER(i));
        g_signal_connect(preset, "clicked", G_CALLBACK(choose_preset), editor);
        gtk_box_append(GTK_BOX(buttons), preset);
    }
    gtk_box_append(GTK_BOX(gradient), buttons);
    editor->start = color_button(editor, "start", presets[0].start);
    editor->end = color_button(editor, "end", presets[0].end);
    GtkWidget *swatches = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_box_append(GTK_BOX(swatches), editor->start);
    gtk_box_append(GTK_BOX(swatches), editor->end);
    gtk_box_append(GTK_BOX(gradient), line("Gradient colors", swatches));
    editor->angle = slider(editor, "angle", 150, 360);
    gtk_box_append(GTK_BOX(gradient), line("Angle", editor->angle));
    gtk_box_append(GTK_BOX(box), gradient);
    editor->choose = gtk_button_new_with_label(g_file_test(home->image_path, G_FILE_TEST_IS_REGULAR)
        ? "Change image…" : "Choose image…");
    g_signal_connect(editor->choose, "clicked", G_CALLBACK(choose_photo), editor);
    editor->options[3] = editor->choose;
    gtk_box_append(GTK_BOX(box), editor->choose);
    editor->intensity = slider(editor, "intensity", 100, 100);
    gtk_box_append(GTK_BOX(box), line("Intensity", editor->intensity));
    gtk_box_append(GTK_BOX(box), gtk_separator_new(GTK_ORIENTATION_HORIZONTAL));
    editor->tiles = toggle(editor, "tiles", "Show sites from the Home bookmark folder");
    editor->field = toggle(editor, "field", "Show the search field even on a plain background");
    editor->upper = toggle(editor, "upper", "Position the field near the top");
    gtk_box_append(GTK_BOX(box), editor->tiles);
    gtk_box_append(GTK_BOX(box), editor->field);
    gtk_box_append(GTK_BOX(box), editor->upper);
    const char *sizes[] = {"Medium", "Small", "Large", NULL};
    editor->size = gtk_drop_down_new_from_strings(sizes);
    guint size = g_key_file_get_integer(home->state, "home", "size", NULL);
    gtk_drop_down_set_selected(GTK_DROP_DOWN(editor->size), size < 3 ? size : 0);
    gtk_box_append(GTK_BOX(box), line("Field size", editor->size));
    editor->error = gtk_label_new("");
    gtk_label_set_wrap(GTK_LABEL(editor->error), TRUE);
    gtk_widget_add_css_class(editor->error, "error");
    gtk_box_append(GTK_BOX(box), editor->error);
    editor->save = gtk_button_new_with_label("Save");
    gtk_widget_add_css_class(editor->save, "suggested-action");
    g_signal_connect(editor->save, "clicked", G_CALLBACK(apply_settings), editor);
    gtk_box_append(GTK_BOX(box), editor->save);
    gtk_window_set_default_widget(window, editor->save);
    g_signal_connect(editor->mode, "notify::selected", G_CALLBACK(selected_mode), editor);
    selected_mode(GTK_DROP_DOWN(editor->mode), NULL, editor);
    gtk_window_present(window);
}
