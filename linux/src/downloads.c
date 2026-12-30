#include "downloads.h"
#include "address.h"

#include <string.h>

struct DownloadRow {
    GtkWidget *root, *name, *source, *status, *progress;
    GtkWidget *open, *reveal, *cancel, *retry, *remove;
};

static void update_item(DownloadItem *item);
static void refresh(Downloads *downloads);
static void add_row(DownloadItem *item, gboolean prepend);

static gboolean done(const DownloadItem *item) {
    return item->finished || item->failed;
}

static void item_free(gpointer data) {
    DownloadItem *item = data;
    if (item->download) g_signal_handlers_disconnect_by_data(item->download, item);
    g_clear_object(&item->download);
    g_free(item->row);
    g_free(item->group);
    g_free(item->space);
    g_free(item->directory);
    g_free(item->path);
    g_free(item->filename);
    g_free(item->error);
    g_free(item->url);
    g_free(item);
}

/* Keep the legacy group key when reading a record. New entries need distinct
 * identities even when a failed transfer and its retry use the same path. */
static void persist(DownloadItem *item) {
    if (item->private_tab || !item->path) return;
    if (!item->group) {
        g_autofree char *id = g_uuid_string_random();
        item->group = g_strconcat("download-", id, NULL);
    }
    GKeyFile *state = item->owner->state;
    const char *group = item->group;
    g_key_file_set_string(state, group, "filename", item->filename);
    g_key_file_set_string(state, group, "path", item->path);
    g_key_file_set_string(state, group, "url", item->url ? item->url : "");
    if (item->space) g_key_file_set_string(state, group, "space", item->space);
    g_key_file_set_int64(state, group, "started", item->started);
    g_key_file_set_uint64(state, group, "bytes", item->bytes);
    g_key_file_set_boolean(state, group, "finished", item->finished);
    g_key_file_set_boolean(state, group, "failed", item->failed);
    g_key_file_set_string(state, group, "error", item->error ? item->error : "");
}

static gint newest_first(gconstpointer left, gconstpointer right) {
    const DownloadItem *a = *(DownloadItem *const *)left, *b = *(DownloadItem *const *)right;
    if (a->started == b->started) return (a->id < b->id) - (a->id > b->id);
    return a->started < b->started ? 1 : -1;
}

void downloads_init(Downloads *downloads, GKeyFile *state, void (*changed)(gpointer, const char *),
                    gboolean (*retry)(gpointer, DownloadItem *), gpointer data) {
    downloads->items = g_ptr_array_new_with_free_func(item_free);
    downloads->state = state;
    downloads->changed = changed;
    downloads->retry = retry;
    downloads->data = data;
    g_auto(GStrv) groups = g_key_file_get_groups(state, NULL);
    for (guint i = 0; groups[i]; i++) {
        const char *key = groups[i];
        if (!g_str_has_prefix(key, "download-")) continue;
        g_autofree char *path = g_key_file_get_string(state, key, "path", NULL);
        if (!path || !g_path_is_absolute(path)) continue;
        DownloadItem *item = g_new0(DownloadItem, 1);
        item->owner = downloads;
        item->id = ++downloads->serial;
        item->group = g_strdup(key);
        item->path = g_steal_pointer(&path);
        item->filename = g_path_get_basename(item->path);
        item->url = g_key_file_get_string(state, key, "url", NULL);
        item->space = g_key_file_get_string(state, key, "space", NULL);
        item->started = g_key_file_get_int64(state, key, "started", NULL);
        item->bytes = g_key_file_get_uint64(state, key, "bytes", NULL);
        item->failed = g_key_file_get_boolean(state, key, "failed", NULL);
        item->finished = !item->failed && g_key_file_get_boolean(state, key, "finished", NULL);
        item->error = g_key_file_get_string(state, key, "error", NULL);
        if (!done(item)) {
            item->failed = TRUE;
            g_free(item->error);
            item->error = g_strdup("Interrupted before completion");
            persist(item);
        }
        g_ptr_array_add(downloads->items, item);
    }
    g_ptr_array_sort(downloads->items, newest_first);
}

void downloads_free(Downloads *downloads) {
    downloads_close(downloads);
    g_clear_pointer(&downloads->items, g_ptr_array_unref);
    g_clear_pointer(&downloads->space, g_free);
}

static gboolean path_used(Downloads *downloads, const char *path) {
    if (g_file_test(path, G_FILE_TEST_EXISTS | G_FILE_TEST_IS_SYMLINK)) return TRUE;
    for (guint i = 0; i < downloads->items->len; i++) {
        DownloadItem *other = g_ptr_array_index(downloads->items, i);
        if (!done(other) && g_strcmp0(other->path, path) == 0) return TRUE;
    }
    return FALSE;
}

char *download_unique_path(Downloads *downloads, const char *directory, const char *name) {
    g_autofree char *base = g_path_get_basename(name && *name ? name : "download");
    if (!*base || g_str_equal(base, ".") || g_str_equal(base, "..") || g_str_equal(base, "/")) {
        g_free(base);
        base = g_strdup("download");
    }
    g_autofree char *path = g_build_filename(directory, base, NULL);
    if (!path_used(downloads, path)) return g_steal_pointer(&path);
    char *dot = strrchr(base, '.');
    g_autofree char *extension = NULL;
    if (dot && dot != base) {
        extension = g_strdup(dot);
        *dot = '\0';
    }
    for (guint i = 1; i < 10000; i++) {
        g_autofree char *next = g_strdup_printf("%s (%u)%s", base, i, extension ? extension : "");
        g_autofree char *candidate = g_build_filename(directory, next, NULL);
        if (!path_used(downloads, candidate)) return g_steal_pointer(&candidate);
    }
    return NULL;
}

static gboolean destination(WebKitDownload *download, const char *suggested, DownloadItem *item) {
    item->path = download_unique_path(item->owner, item->directory, suggested);
    if (!item->path) {
        webkit_download_cancel(download);
        return TRUE;
    }
    item->filename = g_path_get_basename(item->path);
    webkit_download_set_allow_overwrite(download, FALSE);
    webkit_download_set_destination(download, item->path);
    persist(item);
    item->owner->changed(item->owner->data, NULL);
    update_item(item);
    refresh(item->owner);
    return TRUE;
}

static void received(WebKitDownload *download, guint64 length, DownloadItem *item) {
    (void)length;
    if (!item->row) return;
    gint64 now = g_get_monotonic_time();
    if (now - item->updated < 150 * G_TIME_SPAN_MILLISECOND) return;
    item->updated = now;
    item->bytes = webkit_download_get_received_data_length(download);
    update_item(item);
}

static void failed(WebKitDownload *download, GError *error, DownloadItem *item) {
    (void)download;
    item->failed = TRUE;
    item->error = g_strdup(error ? error->message : "Download failed");
}

static void finished(WebKitDownload *download, DownloadItem *item) {
    /* WebKit emits finished after failed, including for cancellations. */
    Downloads *owner = item->owner;
    item->finished = !item->failed;
    item->bytes = webkit_download_get_received_data_length(download);
    g_signal_handlers_disconnect_by_data(download, item);
    g_clear_object(&item->download);
    if (item->forgotten) {
        g_ptr_array_remove(owner->items, item);
        return;
    }
    persist(item);
    update_item(item);
    refresh(owner);
    const char *status = item->failed ? "Download failed or cancelled" : "Download completed";
    owner->changed(owner->data, item->private_tab == owner->private_tab ? status : NULL);
}

void downloads_start(Downloads *downloads, WebKitDownload *download, const char *directory,
                     const char *space, int private_tab) {
    WebKitURIRequest *request = webkit_download_get_request(download);
    DownloadItem *item = g_new0(DownloadItem, 1);
    item->owner = downloads;
    item->download = g_object_ref(download);
    item->id = ++downloads->serial;
    g_object_set_data(G_OBJECT(download), "search-download-id", GUINT_TO_POINTER(item->id));
    item->private_tab = private_tab;
    item->space = g_strdup(space);
    item->started = g_get_real_time();
    item->directory = g_strdup(directory);
    item->url = request ? g_strdup(webkit_uri_request_get_uri(request)) : NULL;
    g_ptr_array_insert(downloads->items, 0, item);
    g_signal_connect(download, "decide-destination", G_CALLBACK(destination), item);
    g_signal_connect(download, "received-data", G_CALLBACK(received), item);
    g_signal_connect(download, "failed", G_CALLBACK(failed), item);
    g_signal_connect(download, "finished", G_CALLBACK(finished), item);
    if (downloads->window && private_tab == downloads->private_tab) {
        add_row(item, TRUE);
        refresh(downloads);
    }
    if (private_tab == downloads->private_tab) downloads->changed(downloads->data, "Download started");
}

DownloadItem *downloads_lookup(Downloads *downloads, WebKitDownload *download) {
    guint id = GPOINTER_TO_UINT(g_object_get_data(G_OBJECT(download), "search-download-id"));
    for (guint i = 0; i < downloads->items->len; i++) {
        DownloadItem *item = g_ptr_array_index(downloads->items, i);
        if (item->id == id) return item;
    }
    return NULL;
}

gboolean downloads_busy(Downloads *downloads, WebKitWebView *view) {
    for (guint i = 0; i < downloads->items->len; i++) {
        DownloadItem *item = g_ptr_array_index(downloads->items, i);
        if (item->download && webkit_download_get_web_view(item->download) == view) return TRUE;
    }
    return FALSE;
}

static gboolean in_scope(const DownloadItem *item) {
    return !item->forgotten && item->private_tab == item->owner->private_tab;
}

gboolean download_matches(DownloadItem *item, const char *folded_query) {
    if (!in_scope(item)) return FALSE;
    if (!folded_query || !*folded_query) return TRUE;
    const char *state = item->finished ? "completed" : item->failed ? "failed" : "downloading";
    g_autofree char *text = g_strjoin(" ", item->filename ? item->filename : "",
        item->url ? item->url : "", item->path ? item->path : "", state,
        item->error ? item->error : "", NULL);
    g_autofree char *folded = g_utf8_casefold(text, -1);
    g_auto(GStrv) terms = g_strsplit_set(folded_query, " \t", -1);
    for (int i = 0; terms[i]; i++)
        if (!strstr(folded, terms[i])) return FALSE;
    return TRUE;
}

static gboolean removable(DownloadItem *item) {
    return !item->download && done(item) && in_scope(item);
}

static void remove_item(DownloadItem *item) {
    Downloads *downloads = item->owner;
    if (item->row) gtk_box_remove(GTK_BOX(downloads->list), item->row->root);
    if (item->group) g_key_file_remove_group(downloads->state, item->group, NULL);
    g_ptr_array_remove(downloads->items, item);
}

static void forget_clicked(GtkButton *button, DownloadItem *item) {
    (void)button;
    if (!removable(item)) return;
    Downloads *downloads = item->owner;
    remove_item(item);
    refresh(downloads);
    downloads->changed(downloads->data, NULL);
}

void downloads_clear_finished(Downloads *downloads) {
    for (guint i = downloads->items->len; i > 0; i--) {
        DownloadItem *item = g_ptr_array_index(downloads->items, i - 1);
        if (removable(item) && download_matches(item, downloads->query)) remove_item(item);
    }
    refresh(downloads);
    downloads->changed(downloads->data, NULL);
}

void downloads_scope(Downloads *downloads, int private_tab, const char *space) {
    if (private_tab == downloads->private_tab && !g_strcmp0(downloads->space, space)) return;
    downloads_close(downloads);
    downloads->private_tab = private_tab;
    g_free(downloads->space);
    downloads->space = g_strdup(space);
}

/* Check the whole list before changing anything, including transfers that
 * are hidden by a search or by the selected tab's privacy scope. */
gboolean downloads_forget_space(Downloads *downloads, const char *space) {
    if (!space || !*space) return FALSE;
    for (guint i = 0; i < downloads->items->len; i++) {
        DownloadItem *item = g_ptr_array_index(downloads->items, i);
        if (!g_strcmp0(item->space, space) && (item->download || !done(item))) return FALSE;
    }
    for (guint i = downloads->items->len; i > 0; i--) {
        DownloadItem *item = g_ptr_array_index(downloads->items, i - 1);
        if (!g_strcmp0(item->space, space)) remove_item(item);
    }
    refresh(downloads);
    return TRUE;
}

void downloads_forget_private(Downloads *downloads, int tab_id) {
    if (!tab_id) return;
    if (downloads->private_tab == tab_id) downloads_close(downloads);
    for (guint i = downloads->items->len; i > 0; i--) {
        DownloadItem *item = g_ptr_array_index(downloads->items, i - 1);
        if (item->private_tab != tab_id) continue;
        if (item->download) item->forgotten = TRUE;
        else remove_item(item);
    }
}

static void refresh(Downloads *downloads) {
    if (!downloads->window) return;
    guint count = 0, finished_count = 0;
    for (guint i = 0; i < downloads->items->len; i++) {
        DownloadItem *item = g_ptr_array_index(downloads->items, i);
        if (!item->row) continue;
        gboolean show = download_matches(item, downloads->query);
        gtk_widget_set_visible(item->row->root, show);
        if (!show) continue;
        count++;
        if (removable(item)) finished_count++;
    }
    gtk_label_set_text(GTK_LABEL(downloads->empty), downloads->query && *downloads->query
        ? "No downloads match this search" : "No downloads yet");
    gtk_widget_set_visible(downloads->empty, !count);
    gtk_widget_set_sensitive(downloads->clear, finished_count != 0);
    gtk_button_set_label(GTK_BUTTON(downloads->clear), downloads->query && *downloads->query
        ? "Clear finished matches" : "Clear finished");
    g_autofree char *status = g_strdup_printf("%u shown · %u in progress", count, count - finished_count);
    gtk_label_set_text(GTK_LABEL(downloads->summary), status);
}

static void search_changed(GtkEditable *entry, Downloads *downloads) {
    g_free(downloads->query);
    downloads->query = g_utf8_casefold(gtk_editable_get_text(entry), -1);
    g_strstrip(downloads->query);
    refresh(downloads);
}

static void cancel_clicked(GtkButton *button, DownloadItem *item) {
    (void)button;
    if (item->download && !done(item)) webkit_download_cancel(item->download);
}

static gboolean can_retry(DownloadItem *item) {
    if (!item->failed || !item->space || g_strcmp0(item->space, item->owner->space) ||
        !address_is_web(item->url) || !removable(item)) return FALSE;
    g_autofree char *url = address_web_only(item->url);
    return url != NULL;
}

static void retry_clicked(GtkButton *button, DownloadItem *item) {
    (void)button;
    Downloads *downloads = item->owner;
    if (!can_retry(item) || !downloads->retry(downloads->data, item))
        gtk_label_set_text(GTK_LABEL(downloads->summary), "Reopen the original space to retry");
    else
        gtk_editable_set_text(GTK_EDITABLE(downloads->search), "");
}

static void launched(GObject *source, GAsyncResult *result, gpointer data) {
    g_autoptr(GtkLabel) label = GTK_LABEL(data);
    g_autoptr(GError) error = NULL;
    GtkFileLauncher *launcher = GTK_FILE_LAUNCHER(source);
    if (g_object_get_data(source, "reveal"))
        gtk_file_launcher_open_containing_folder_finish(launcher, result, &error);
    else
        gtk_file_launcher_launch_finish(launcher, result, &error);
    if (error && !g_error_matches(error, GTK_DIALOG_ERROR, GTK_DIALOG_ERROR_DISMISSED))
        gtk_label_set_text(label, error->message);
}

static gboolean available(DownloadItem *item) {
    return item->finished && item->path && g_file_test(item->path, G_FILE_TEST_IS_REGULAR);
}

static void open_clicked(GtkButton *button, DownloadItem *item) {
    if (!available(item)) {
        update_item(item);
        return;
    }
    g_autoptr(GFile) file = g_file_new_for_path(item->path);
    g_autoptr(GtkFileLauncher) launcher = gtk_file_launcher_new(file);
    GtkWindow *window = GTK_WINDOW(item->owner->window);
    GtkWidget *summary = g_object_ref(item->owner->summary);
    if (GTK_WIDGET(button) == item->row->reveal) {
        g_object_set_data(G_OBJECT(launcher), "reveal", GINT_TO_POINTER(1));
        gtk_file_launcher_open_containing_folder(launcher, window, NULL, launched, summary);
    } else {
        gtk_file_launcher_launch(launcher, window, NULL, launched, summary);
    }
}

static void update_item(DownloadItem *item) {
    DownloadRow *row = item->row;
    if (!row) return;
    gboolean running = !done(item);
    gboolean exists = available(item);
    gtk_label_set_text(GTK_LABEL(row->name), item->filename ? item->filename : "Starting download…");
    gtk_widget_set_tooltip_text(row->name, item->path);
    g_autofree char *site = address_site(item->url);
    g_autoptr(GDateTime) date = item->started > 0
        ? g_date_time_new_from_unix_local(item->started / G_TIME_SPAN_SECOND) : NULL;
    g_autofree char *time = date ? g_date_time_format(date, "%x %H:%M") : NULL;
    const char *source = site ? site : item->url && g_str_has_prefix(item->url, "file:") ? "Local file" : "Download";
    g_autofree char *detail = time ? g_strconcat(source, " · ", time, NULL) : g_strdup(source);
    gtk_label_set_text(GTK_LABEL(row->source), detail);
    g_autofree char *size = g_format_size(item->bytes);
    g_autofree char *status = NULL;
    if (running) {
        double fraction = CLAMP(webkit_download_get_estimated_progress(item->download), 0.0, 1.0);
        gtk_progress_bar_set_fraction(GTK_PROGRESS_BAR(row->progress), fraction);
        status = g_strdup_printf("Downloading · %s · %.0f%%", size, 100 * fraction);
    } else if (item->failed) {
        status = g_strdup_printf("Failed · %s", item->error && *item->error ? item->error : "Interrupted");
    } else if (!exists) {
        status = g_strdup("File moved or removed");
    } else {
        status = item->bytes ? g_strconcat("Completed · ", size, NULL) : g_strdup("Completed");
    }
    gtk_label_set_text(GTK_LABEL(row->status), status);
    gtk_widget_set_tooltip_text(row->status, status);
    gtk_widget_set_visible(row->progress, running);
    gtk_widget_set_visible(row->cancel, running);
    gtk_widget_set_visible(row->retry, can_retry(item));
    gtk_widget_set_visible(row->remove, removable(item));
    gtk_widget_set_visible(row->open, exists);
    gtk_widget_set_visible(row->reveal, exists);
}

static GtkWidget *text_label(const char *style) {
    GtkWidget *widget = gtk_label_new("");
    gtk_label_set_xalign(GTK_LABEL(widget), 0);
    gtk_label_set_ellipsize(GTK_LABEL(widget), PANGO_ELLIPSIZE_MIDDLE);
    gtk_label_set_single_line_mode(GTK_LABEL(widget), TRUE);
    gtk_widget_set_hexpand(widget, TRUE);
    if (style) gtk_widget_add_css_class(widget, style);
    return widget;
}

static GtkWidget *action(GtkWidget *box, const char *icon, const char *title,
                         GCallback callback, DownloadItem *item) {
    GtkWidget *button = gtk_button_new_from_icon_name(icon);
    gtk_widget_set_tooltip_text(button, title);
    gtk_accessible_update_property(GTK_ACCESSIBLE(button), GTK_ACCESSIBLE_PROPERTY_LABEL, title, -1);
    gtk_widget_set_valign(button, GTK_ALIGN_CENTER);
    gtk_button_set_has_frame(GTK_BUTTON(button), FALSE);
    g_signal_connect(button, "clicked", callback, item);
    gtk_box_append(GTK_BOX(box), button);
    return button;
}

static void add_row(DownloadItem *item, gboolean prepend) {
    DownloadRow *row = item->row = g_new0(DownloadRow, 1);
    row->root = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    GtkWidget *line = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
    GtkWidget *labels = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
    row->name = text_label("heading");
    row->source = text_label("dim-label");
    row->status = text_label(NULL);
    row->progress = gtk_progress_bar_new();
    gtk_box_append(GTK_BOX(labels), row->name);
    gtk_box_append(GTK_BOX(labels), row->source);
    gtk_box_append(GTK_BOX(labels), row->status);
    gtk_box_append(GTK_BOX(line), labels);
    row->open = action(line, "document-open-symbolic", "Open file", G_CALLBACK(open_clicked), item);
    row->reveal = action(line, "folder-open-symbolic", "Show in folder", G_CALLBACK(open_clicked), item);
    row->cancel = action(line, "process-stop-symbolic", "Cancel transfer", G_CALLBACK(cancel_clicked), item);
    row->retry = action(line, "view-refresh-symbolic", "Retry download", G_CALLBACK(retry_clicked), item);
    row->remove = action(line, "edit-clear-symbolic", "Remove from history", G_CALLBACK(forget_clicked), item);
    gtk_box_append(GTK_BOX(row->root), line);
    gtk_box_append(GTK_BOX(row->root), row->progress);
    gtk_box_append(GTK_BOX(row->root), gtk_separator_new(GTK_ORIENTATION_HORIZONTAL));
    if (item->download) item->bytes = webkit_download_get_received_data_length(item->download);
    update_item(item);
    GtkBox *box = GTK_BOX(item->owner->list);
    if (prepend) gtk_box_prepend(box, row->root);
    else gtk_box_append(box, row->root);
}

static void release_rows(Downloads *downloads) {
    if (!downloads->window) return;
    downloads->window = NULL;
    for (guint i = 0; i < downloads->items->len; i++) {
        DownloadItem *item = g_ptr_array_index(downloads->items, i);
        g_clear_pointer(&item->row, g_free);
    }
    downloads->list = downloads->search = downloads->empty = downloads->clear = downloads->summary = NULL;
    g_clear_pointer(&downloads->query, g_free);
}

void downloads_close(Downloads *downloads) {
    if (!downloads->window) return;
    GtkWindow *window = GTK_WINDOW(downloads->window);
    g_signal_handlers_disconnect_by_data(window, downloads);
    release_rows(downloads);
    gtk_window_destroy(window);
}

static gboolean close_requested(GtkWindow *window, Downloads *downloads) {
    (void)window;
    downloads_close(downloads);
    return TRUE;
}

static gboolean download_key(GtkEventControllerKey *keys, guint key, guint code,
                             GdkModifierType mods, Downloads *downloads) {
    (void)keys;
    (void)code;
    if (key == GDK_KEY_Escape) {
        if (*gtk_editable_get_text(GTK_EDITABLE(downloads->search)))
            gtk_editable_set_text(GTK_EDITABLE(downloads->search), "");
        else downloads_close(downloads);
        return TRUE;
    }
    if (key == GDK_KEY_f && (mods & GDK_CONTROL_MASK)) {
        gtk_widget_grab_focus(downloads->search);
        gtk_editable_select_region(GTK_EDITABLE(downloads->search), 0, -1);
        return TRUE;
    }
    return FALSE;
}

void downloads_open(Downloads *downloads, GtkWindow *parent) {
    if (downloads->window) {
        gtk_window_present(GTK_WINDOW(downloads->window));
        return;
    }
    downloads->window = gtk_window_new();
    GtkWindow *window = GTK_WINDOW(downloads->window);
    gtk_window_set_title(window, downloads->private_tab ? "Private downloads" : "Downloads");
    gtk_window_set_default_size(window, 560, 430);
    gtk_window_set_transient_for(window, parent);
    gtk_window_set_destroy_with_parent(window, TRUE);
    g_signal_connect(window, "close-request", G_CALLBACK(close_requested), downloads);
    g_signal_connect_swapped(window, "destroy", G_CALLBACK(release_rows), downloads);
    GtkEventController *keys = gtk_event_controller_key_new();
    gtk_event_controller_set_propagation_phase(keys, GTK_PHASE_CAPTURE);
    g_signal_connect(keys, "key-pressed", G_CALLBACK(download_key), downloads);
    gtk_widget_add_controller(GTK_WIDGET(window), keys);
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 12);
    gtk_widget_set_margin_start(box, 16);
    gtk_widget_set_margin_end(box, 16);
    gtk_widget_set_margin_top(box, 16);
    gtk_widget_set_margin_bottom(box, 16);
    gtk_window_set_child(window, box);
    downloads->search = gtk_search_entry_new();
    g_object_set(downloads->search, "placeholder-text", "Search downloads", NULL);
    g_signal_connect(downloads->search, "changed", G_CALLBACK(search_changed), downloads);
    gtk_box_append(GTK_BOX(box), downloads->search);
    downloads->empty = gtk_label_new(NULL);
    gtk_widget_add_css_class(downloads->empty, "dim-label");
    gtk_box_append(GTK_BOX(box), downloads->empty);
    GtkWidget *scroll = gtk_scrolled_window_new();
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroll), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_widget_set_vexpand(scroll, TRUE);
    downloads->list = gtk_box_new(GTK_ORIENTATION_VERTICAL, 10);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll), downloads->list);
    gtk_box_append(GTK_BOX(box), scroll);
    GtkWidget *footer = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    downloads->summary = text_label(NULL);
    gtk_box_append(GTK_BOX(footer), downloads->summary);
    downloads->clear = gtk_button_new();
    gtk_widget_set_tooltip_text(downloads->clear, "Clear visible finished and failed entries. Files are kept.");
    g_signal_connect_swapped(downloads->clear, "clicked", G_CALLBACK(downloads_clear_finished), downloads);
    gtk_box_append(GTK_BOX(footer), downloads->clear);
    gtk_box_append(GTK_BOX(box), footer);
    GtkWidget *note = gtk_label_new(downloads->private_tab
        ? "Only this private tab’s downloads are shown. Files stay on disk when you close it."
        : "Removing a download from history keeps the file on disk.");
    gtk_label_set_xalign(GTK_LABEL(note), 0);
    gtk_label_set_wrap(GTK_LABEL(note), TRUE);
    gtk_widget_add_css_class(note, "dim-label");
    gtk_box_append(GTK_BOX(box), note);
    for (guint i = 0; i < downloads->items->len; i++) {
        DownloadItem *item = g_ptr_array_index(downloads->items, i);
        if (in_scope(item)) add_row(item, FALSE);
    }
    refresh(downloads);
    gtk_window_present(window);
    gtk_widget_grab_focus(downloads->search);
}
