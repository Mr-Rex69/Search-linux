#include <gtk/gtk.h>
#include <string.h>
#include <webkit/webkit.h>

#define APP_ID "com.mrrex.SearchLinux"
#define SEARCH_URL "https://duckduckgo.com/?q="

typedef struct {
    GtkApplication *app;
    GtkWidget *window;
    GtkWidget *tabs;
    GtkWidget *address;
    GtkWidget *status;
    char *state_path;
    GKeyFile *state;
    gboolean restoring;
} Browser;

static char *normalise_address(const char *input) {
    char *value = g_strdup(input ? input : "");
    g_strstrip(value);
    if (!*value) {
        g_free(value);
        return g_strdup("about:blank");
    }
    if (g_str_has_prefix(value, "about:") ||
        g_str_has_prefix(value, "file://") ||
        g_str_has_prefix(value, "http://") ||
        g_str_has_prefix(value, "https://")) return value;

    if (strchr(value, ' ') || !strchr(value, '.')) {
        char *escaped = g_uri_escape_string(value, NULL, FALSE);
        char *url = g_strconcat(SEARCH_URL, escaped, NULL);
        g_free(escaped);
        g_free(value);
        return url;
    }
    char *url = g_strconcat("https://", value, NULL);
    g_free(value);
    return url;
}

static WebKitWebView *current_view(Browser *browser) {
    int index = gtk_notebook_get_current_page(GTK_NOTEBOOK(browser->tabs));
    GtkWidget *page = gtk_notebook_get_nth_page(GTK_NOTEBOOK(browser->tabs), index);
    return page ? WEBKIT_WEB_VIEW(page) : NULL;
}

static void navigate(Browser *browser, const char *text);

static void save_session(Browser *browser) {
    if (!browser->state || !browser->tabs || browser->restoring) return;
    gsize count = (gsize)gtk_notebook_get_n_pages(GTK_NOTEBOOK(browser->tabs));
    GPtrArray *uris = g_ptr_array_new_with_free_func(g_free);
    for (gsize i = 0; i < count; i++) {
        GtkWidget *page = gtk_notebook_get_nth_page(GTK_NOTEBOOK(browser->tabs), (int)i);
        const char *uri = webkit_web_view_get_uri(WEBKIT_WEB_VIEW(page));
        g_ptr_array_add(uris, g_strdup(uri && *uri ? uri : "about:blank"));
    }
    g_ptr_array_add(uris, NULL);
    g_key_file_set_string_list(browser->state, "session", "tabs",
                               (const gchar * const *)uris->pdata, count);
    g_key_file_set_integer(browser->state, "session", "active",
                           gtk_notebook_get_current_page(GTK_NOTEBOOK(browser->tabs)));
    gsize length = 0;
    char *data = g_key_file_to_data(browser->state, &length, NULL);
    if (data) {
        GError *error = NULL;
        if (!g_file_set_contents(browser->state_path, data, (gssize)length, &error)) {
            g_warning("Could not save browser state: %s", error->message);
            g_clear_error(&error);
        }
        g_free(data);
    }
    g_ptr_array_unref(uris);
}

static void record_history(Browser *browser, const char *uri) {
    if (!uri || !*uri || g_str_has_prefix(uri, "about:")) return;
    gsize length = 0;
    GError *error = NULL;
    char **old = g_key_file_get_string_list(browser->state, "history", "items",
                                             &length, &error);
    g_clear_error(&error);
    GPtrArray *items = g_ptr_array_new_with_free_func(g_free);
    g_ptr_array_add(items, g_strdup(uri));
    for (gsize i = 0; old && old[i] && items->len < 200; i++) {
        if (g_strcmp0(old[i], uri) != 0) g_ptr_array_add(items, g_strdup(old[i]));
    }
    g_ptr_array_add(items, NULL);
    g_key_file_set_string_list(browser->state, "history", "items",
                               (const gchar * const *)items->pdata, items->len - 1);
    g_strfreev(old);
    g_ptr_array_unref(items);
}

static void update_address(WebKitWebView *view, GParamSpec *pspec, Browser *browser) {
    (void)pspec;
    const char *uri = webkit_web_view_get_uri(view);
    if (view == current_view(browser))
        gtk_editable_set_text(GTK_EDITABLE(browser->address), uri ? uri : "");
    if (uri) record_history(browser, uri);
    save_session(browser);
}

static void update_title(WebKitWebView *view, GParamSpec *pspec, Browser *browser) {
    (void)pspec;
    const char *title = webkit_web_view_get_title(view);
    GtkWidget *label = g_object_get_data(G_OBJECT(view), "tab-title");
    if (label) gtk_label_set_text(GTK_LABEL(label),
                                  title && *title ? title : "New tab");
    if (view == current_view(browser))
        gtk_window_set_title(GTK_WINDOW(browser->window),
                             title && *title ? title : "Search");
}


static void saved_row_activated(GtkListBox *list, GtkListBoxRow *row,
                                Browser *browser) {
    (void)list;
    GtkWidget *label = gtk_list_box_row_get_child(row);
    const char *uri = gtk_label_get_text(GTK_LABEL(label));
    navigate(browser, uri);
    gtk_widget_grab_focus(browser->address);
}

static void show_saved_items(Browser *browser, const char *group,
                             const char *title) {
    GtkWidget *dialog = gtk_window_new();
    gtk_window_set_title(GTK_WINDOW(dialog), title);
    gtk_window_set_default_size(GTK_WINDOW(dialog), 560, 480);
    gtk_window_set_transient_for(GTK_WINDOW(dialog), GTK_WINDOW(browser->window));
    gtk_window_set_modal(GTK_WINDOW(dialog), FALSE);

    GtkWidget *scroll = gtk_scrolled_window_new();
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroll),
                                   GTK_POLICY_AUTOMATIC, GTK_POLICY_AUTOMATIC);
    GtkWidget *list = gtk_list_box_new();
    gtk_list_box_set_selection_mode(GTK_LIST_BOX(list), GTK_SELECTION_SINGLE);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll), list);
    gtk_window_set_child(GTK_WINDOW(dialog), scroll);

    gsize count = 0;
    GError *error = NULL;
    char **items = g_key_file_get_string_list(browser->state, group, "items",
                                               &count, &error);
    g_clear_error(&error);
    for (gsize i = 0; items && i < count; i++) {
        GtkWidget *row = gtk_list_box_row_new();
        GtkWidget *label = gtk_label_new(items[i]);
        gtk_label_set_xalign(GTK_LABEL(label), 0.0f);
        gtk_label_set_ellipsize(GTK_LABEL(label), PANGO_ELLIPSIZE_MIDDLE);
        gtk_widget_set_margin_start(label, 12);
        gtk_widget_set_margin_end(label, 12);
        gtk_widget_set_margin_top(label, 10);
        gtk_widget_set_margin_bottom(label, 10);
        gtk_list_box_row_set_child(GTK_LIST_BOX_ROW(row), label);
        gtk_list_box_append(GTK_LIST_BOX(list), row);
    }
    g_strfreev(items);
    g_signal_connect(list, "row-activated",
                     G_CALLBACK(saved_row_activated), browser);
    gtk_window_present(GTK_WINDOW(dialog));
}

static void add_bookmark(GtkButton *button, Browser *browser) {
    (void)button;
    WebKitWebView *view = current_view(browser);
    const char *uri = view ? webkit_web_view_get_uri(view) : NULL;
    if (!uri || !*uri || g_str_has_prefix(uri, "about:")) return;

    gsize count = 0;
    GError *error = NULL;
    char **old = g_key_file_get_string_list(browser->state, "bookmarks",
                                             "items", &count, &error);
    g_clear_error(&error);
    for (gsize i = 0; old && i < count; i++) {
        if (g_strcmp0(old[i], uri) == 0) {
            g_strfreev(old);
            gtk_label_set_text(GTK_LABEL(browser->status), "Already bookmarked");
            return;
        }
    }
    GPtrArray *items = g_ptr_array_new_with_free_func(g_free);
    g_ptr_array_add(items, g_strdup(uri));
    for (gsize i = 0; old && old[i]; i++)
        g_ptr_array_add(items, g_strdup(old[i]));
    g_ptr_array_add(items, NULL);
    g_key_file_set_string_list(browser->state, "bookmarks", "items",
                               (const gchar * const *)items->pdata,
                               items->len - 1);
    g_strfreev(old);
    g_ptr_array_unref(items);
    save_session(browser);
    gtk_label_set_text(GTK_LABEL(browser->status), "Bookmark saved");
}

static void show_bookmarks(GtkButton *button, Browser *browser) {
    (void)button;
    show_saved_items(browser, "bookmarks", "Bookmarks");
}

static void show_history(GtkButton *button, Browser *browser) {
    (void)button;
    show_saved_items(browser, "history", "History");
}



static const char *privacy_script =
"(function(){"
"const rules=['doubleclick.net','googlesyndication.com','adservice.google.com','googletagmanager.com','google-analytics.com','connect.facebook.net','pixel.facebook.com'];"
"const blocked=u=>{try{const h=new URL(u,location.href).hostname;return rules.some(r=>h===r||h.endsWith('.'+r));}catch(e){return false;}};"
"const oldFetch=window.fetch;window.fetch=function(input,init){const u=typeof input==='string'?input:input.url;if(blocked(u))return Promise.resolve(new Response('',{status:204}));return oldFetch.apply(this,arguments);};"
"const oldOpen=XMLHttpRequest.prototype.open;XMLHttpRequest.prototype.open=function(m,u){if(blocked(u)){this.__searchBlocked=true;return oldOpen.call(this,m,'data:text/plain,');}return oldOpen.apply(this,arguments);};"
"const css='[id*=ad-container],[id*=google_ads],[class*=ad-slot],[class*=advertisement],[aria-label*=advertisement i],.adsbygoogle,iframe[src*=doubleclick] {display:none!important;visibility:hidden!important}';"
"const s=document.createElement('style');s.textContent=css;(document.head||document.documentElement).appendChild(s);"
"})();";

static void show_downloads(GtkButton *button, Browser *browser) {
    (void)button;
    GtkWidget *window = gtk_window_new();
    gtk_window_set_title(GTK_WINDOW(window), "Downloads");
    gtk_window_set_default_size(GTK_WINDOW(window), 560, 360);
    gtk_window_set_transient_for(GTK_WINDOW(window), GTK_WINDOW(browser->window));
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_widget_set_margin_start(box, 12);
    gtk_widget_set_margin_end(box, 12);
    gtk_widget_set_margin_top(box, 12);
    gtk_widget_set_margin_bottom(box, 12);
    gtk_window_set_child(GTK_WINDOW(window), box);
    GtkWidget *label = gtk_label_new("Downloads are saved in your Downloads folder.");
    gtk_box_append(GTK_BOX(box), label);
    GtkWidget *list = gtk_list_box_new();
    gtk_widget_set_vexpand(list, TRUE);
    gtk_box_append(GTK_BOX(box), list);
    GList *downloads = g_object_get_data(G_OBJECT(browser->app), "downloads");
    for (GList *it = downloads; it; it = it->next) {
        WebKitDownload *download = WEBKIT_DOWNLOAD(it->data);
        const char *dest = webkit_download_get_destination(download);
        char *name = dest ? g_filename_from_uri(dest, NULL, NULL) : NULL;
        GtkWidget *row = gtk_label_new(name ? name : "Download in progress");
        gtk_label_set_xalign(GTK_LABEL(row), 0.0f);
        gtk_list_box_append(GTK_LIST_BOX(list), row);
        g_free(name);
    }
    gtk_window_present(GTK_WINDOW(window));
}

static void download_started(WebKitWebContext *context, WebKitDownload *download,
                             Browser *browser) {
    (void)context;
    WebKitURIRequest *request = webkit_download_get_request(download);
    const char *download_uri = request ? webkit_uri_request_get_uri(request) : NULL;
    char *filename = download_uri ? g_path_get_basename(download_uri) : g_strdup("download");
    const char *downloads_dir = g_get_user_special_dir(G_USER_DIRECTORY_DOWNLOAD);
    if (!downloads_dir) downloads_dir = g_get_home_dir();
    char *path = g_build_filename(downloads_dir,
                                  filename ? filename : "download", NULL);
    char *uri = g_filename_to_uri(path, NULL, NULL);
    if (uri) {
        webkit_download_set_allow_overwrite(download, TRUE);
        webkit_download_set_destination(download, uri);
    }
    GList *items = g_object_get_data(G_OBJECT(browser->app), "downloads");
    items = g_list_append(items, g_object_ref(download));
    g_object_set_data(G_OBJECT(browser->app), "downloads", items);
    gtk_label_set_text(GTK_LABEL(browser->status), "Download started");
    g_free(uri);
    g_free(path);
    g_free(filename);
}

static void reader_finished(GObject *object, GAsyncResult *result,
                            gpointer user_data) {
    Browser *browser = user_data;
    GError *error = NULL;
    JSCValue *value = webkit_web_view_evaluate_javascript_finish(
        WEBKIT_WEB_VIEW(object), result, &error);
    char *content = value ? jsc_value_to_string(value) : NULL;
    GtkWidget *window = gtk_window_new();
    gtk_window_set_title(GTK_WINDOW(window), "Reader");
    gtk_window_set_default_size(GTK_WINDOW(window), 760, 820);
    gtk_window_set_transient_for(GTK_WINDOW(window), GTK_WINDOW(browser->window));
    GtkWidget *scroll = gtk_scrolled_window_new();
    GtkWidget *text = gtk_text_view_new();
    gtk_text_view_set_wrap_mode(GTK_TEXT_VIEW(text), GTK_WRAP_WORD_CHAR);
    gtk_text_view_set_editable(GTK_TEXT_VIEW(text), FALSE);
    gtk_text_view_set_left_margin(GTK_TEXT_VIEW(text), 36);
    gtk_text_view_set_right_margin(GTK_TEXT_VIEW(text), 36);
    gtk_text_view_set_top_margin(GTK_TEXT_VIEW(text), 28);
    gtk_text_view_set_bottom_margin(GTK_TEXT_VIEW(text), 28);
    gtk_text_buffer_set_text(gtk_text_view_get_buffer(GTK_TEXT_VIEW(text)),
                             content ? content : (error ? error->message : "No readable text found."),
                             -1);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll), text);
    gtk_window_set_child(GTK_WINDOW(window), scroll);
    gtk_window_present(GTK_WINDOW(window));
    if (value) g_object_unref(value);
    g_free(content);
    g_clear_error(&error);
}

static void open_reader(GtkButton *button, Browser *browser) {
    (void)button;
    WebKitWebView *view = current_view(browser);
    if (!view) return;
    const char *script =
        "(()=>{const a=document.querySelector('article')||document.querySelector('main')||document.body;"
        "return (a.innerText||'').trim();})()";
    webkit_web_view_evaluate_javascript(view, script, -1, NULL, NULL, NULL,
                                        reader_finished, browser);
}

static void apply_element_rule(GtkButton *button, gpointer user_data) {
    (void)button;
    gpointer *data = user_data;
    Browser *browser = data[0];
    GtkWidget *entry = data[1];
    const char *selector = gtk_editable_get_text(GTK_EDITABLE(entry));
    if (!selector || !*selector || strlen(selector) > 512) return;
    WebKitWebView *view = current_view(browser);
    if (!view) return;
    WebKitUserContentManager *manager =
        g_object_get_data(G_OBJECT(view), "content-manager");
    if (!manager) return;
    char *css = g_strdup_printf("%s { display:none !important; visibility:hidden !important; }", selector);
    WebKitUserStyleSheet *sheet = webkit_user_style_sheet_new(
        css, WEBKIT_USER_CONTENT_INJECT_ALL_FRAMES,
        WEBKIT_USER_STYLE_LEVEL_USER, NULL, NULL);
    webkit_user_content_manager_add_style_sheet(manager, sheet);
    webkit_user_style_sheet_unref(sheet);
    g_free(css);
    gtk_label_set_text(GTK_LABEL(browser->status), "Element hiding rule applied to this tab");
}

static void show_element_hider(GtkButton *button, Browser *browser) {
    (void)button;
    GtkWidget *window = gtk_window_new();
    gtk_window_set_title(GTK_WINDOW(window), "Hide page element");
    gtk_window_set_default_size(GTK_WINDOW(window), 460, 120);
    gtk_window_set_transient_for(GTK_WINDOW(window), GTK_WINDOW(browser->window));
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_widget_set_margin_start(box, 12);
    gtk_widget_set_margin_end(box, 12);
    gtk_widget_set_margin_top(box, 12);
    gtk_widget_set_margin_bottom(box, 12);
    GtkWidget *entry = gtk_entry_new();
    gtk_widget_set_hexpand(entry, TRUE);
    gtk_entry_set_placeholder_text(GTK_ENTRY(entry), "CSS selector, e.g. .sidebar");
    GtkWidget *apply = gtk_button_new_with_label("Hide");
    gpointer *data = g_new(gpointer, 2);
    data[0] = browser;
    data[1] = entry;
    g_object_set_data_full(G_OBJECT(apply), "rule-data", data, g_free);
    g_signal_connect(apply, "clicked", G_CALLBACK(apply_element_rule), data);
    gtk_box_append(GTK_BOX(box), entry);
    gtk_box_append(GTK_BOX(box), apply);
    gtk_window_set_child(GTK_WINDOW(window), box);
    gtk_window_present(GTK_WINDOW(window));
}

static void install_privacy_tools(WebKitUserContentManager *manager) {
    WebKitUserScript *script = webkit_user_script_new(
        privacy_script, WEBKIT_USER_CONTENT_INJECT_ALL_FRAMES,
        WEBKIT_USER_SCRIPT_INJECT_AT_DOCUMENT_START, NULL, NULL);
    webkit_user_content_manager_add_script(manager, script);
    webkit_user_script_unref(script);

}

static void navigate(Browser *browser, const char *text) {
    WebKitWebView *view = current_view(browser);
    if (!view) return;
    char *uri = normalise_address(text);
    webkit_web_view_load_uri(view, uri);
    g_free(uri);
}

static void address_activate(GtkEntry *entry, Browser *browser) {
    navigate(browser, gtk_editable_get_text(GTK_EDITABLE(entry)));
    WebKitWebView *view = current_view(browser);
    if (view) gtk_widget_grab_focus(GTK_WIDGET(view));
}

static void go_back(GtkButton *button, Browser *browser) {
    (void)button;
    WebKitWebView *view = current_view(browser);
    if (view && webkit_web_view_can_go_back(view)) webkit_web_view_go_back(view);
}

static void go_forward(GtkButton *button, Browser *browser) {
    (void)button;
    WebKitWebView *view = current_view(browser);
    if (view && webkit_web_view_can_go_forward(view)) webkit_web_view_go_forward(view);
}

static void reload_page(GtkButton *button, Browser *browser) {
    (void)button;
    WebKitWebView *view = current_view(browser);
    if (view) webkit_web_view_reload(view);
}

static void add_tab(Browser *browser, const char *uri);

static void close_tab(GtkButton *button, gpointer user_data) {
    (void)button;
    WebKitWebView *view = WEBKIT_WEB_VIEW(user_data);
    Browser *browser = g_object_get_data(G_OBJECT(view), "browser");
    if (!browser) return;
    int page = gtk_notebook_page_num(GTK_NOTEBOOK(browser->tabs), GTK_WIDGET(view));
    if (page >= 0) gtk_notebook_remove_page(GTK_NOTEBOOK(browser->tabs), page);
    if (gtk_notebook_get_n_pages(GTK_NOTEBOOK(browser->tabs)) == 0)
        add_tab(browser, "about:blank");
    save_session(browser);
}

static void add_tab(Browser *browser, const char *uri) {
    WebKitWebView *view = WEBKIT_WEB_VIEW(webkit_web_view_new());
    WebKitUserContentManager *manager =
        webkit_web_view_get_user_content_manager(view);
    install_privacy_tools(manager);
    g_object_set_data_full(G_OBJECT(view), "content-manager",
                           g_object_ref(manager), g_object_unref);
    g_object_unref(manager);
    gtk_widget_set_hexpand(GTK_WIDGET(view), TRUE);
    gtk_widget_set_vexpand(GTK_WIDGET(view), TRUE);
    g_object_set_data(G_OBJECT(view), "browser", browser);

    GtkWidget *tab_box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 5);
    GtkWidget *title = gtk_label_new("Loading…");
    gtk_widget_set_size_request(title, 90, -1);
    gtk_label_set_ellipsize(GTK_LABEL(title), PANGO_ELLIPSIZE_END);
    GtkWidget *close = gtk_button_new_from_icon_name("window-close-symbolic");
    gtk_widget_add_css_class(close, "flat");
    gtk_widget_set_focusable(close, FALSE);
    gtk_widget_set_tooltip_text(close, "Close tab");
    gtk_box_append(GTK_BOX(tab_box), title);
    gtk_box_append(GTK_BOX(tab_box), close);

    int page = gtk_notebook_append_page(GTK_NOTEBOOK(browser->tabs),
                                        GTK_WIDGET(view), tab_box);
    gtk_notebook_set_tab_reorderable(GTK_NOTEBOOK(browser->tabs),
                                     GTK_WIDGET(view), TRUE);
    gtk_notebook_set_current_page(GTK_NOTEBOOK(browser->tabs), page);
    g_object_set_data(G_OBJECT(view), "tab-title", title);

    g_signal_connect(close, "clicked", G_CALLBACK(close_tab), view);
    g_signal_connect(view, "notify::uri", G_CALLBACK(update_address), browser);
    g_signal_connect(view, "notify::title", G_CALLBACK(update_title), browser);
    webkit_web_view_load_uri(view, uri ? uri : "about:blank");
    save_session(browser);
}

static void new_tab(GtkButton *button, Browser *browser) {
    (void)button;
    add_tab(browser, "about:blank");
}

static void switch_tab(GtkNotebook *notebook, GtkWidget *page,
                       guint page_num, Browser *browser) {
    (void)notebook; (void)page; (void)page_num;
    WebKitWebView *view = current_view(browser);
    if (!view) return;
    const char *uri = webkit_web_view_get_uri(view);
    gtk_editable_set_text(GTK_EDITABLE(browser->address), uri ? uri : "");
    const char *title = webkit_web_view_get_title(view);
    gtk_window_set_title(GTK_WINDOW(browser->window),
                         title && *title ? title : "Search");
    save_session(browser);
}

static gboolean key_pressed(GtkEventControllerKey *controller, guint keyval,
                            guint keycode, GdkModifierType state, Browser *browser) {
    (void)controller; (void)keycode;
    gboolean ctrl = (state & GDK_CONTROL_MASK) != 0;
    if (ctrl && (keyval == GDK_KEY_l || keyval == GDK_KEY_L)) {
        gtk_widget_grab_focus(browser->address);
        gtk_editable_select_region(GTK_EDITABLE(browser->address), 0, -1);
        return TRUE;
    }
    if (ctrl && (keyval == GDK_KEY_t || keyval == GDK_KEY_T)) {
        add_tab(browser, "about:blank");
        return TRUE;
    }
    if (ctrl && (keyval == GDK_KEY_w || keyval == GDK_KEY_W)) {
        WebKitWebView *view = current_view(browser);
        if (view) close_tab(NULL, view);
        return TRUE;
    }
    if (ctrl && (keyval == GDK_KEY_r || keyval == GDK_KEY_R)) {
        WebKitWebView *view = current_view(browser);
        if (view) webkit_web_view_reload(view);
        return TRUE;
    }
    if (keyval == GDK_KEY_F5) {
        WebKitWebView *view = current_view(browser);
        if (view) webkit_web_view_reload(view);
        return TRUE;
    }
    return FALSE;
}

static gboolean window_close(GtkWindow *window, Browser *browser) {
    (void)window;
    save_session(browser);
    return FALSE;
}

static void restore_session(Browser *browser) {
    GError *error = NULL;
    gsize count = 0;
    char **uris = g_key_file_get_string_list(browser->state, "session", "tabs",
                                              &count, &error);
    g_clear_error(&error);
    if (!uris || count == 0) {
        g_strfreev(uris);
        add_tab(browser, "https://duckduckgo.com");
        return;
    }
    browser->restoring = TRUE;
    for (gsize i = 0; i < count; i++)
        add_tab(browser, uris[i]);
    browser->restoring = FALSE;
    int active = g_key_file_get_integer(browser->state, "session", "active", NULL);
    if (active >= 0 && active < (int)count)
        gtk_notebook_set_current_page(GTK_NOTEBOOK(browser->tabs), active);
    g_strfreev(uris);
}

static void activate(GtkApplication *app, gpointer user_data) {
    Browser *browser = user_data;
    if (browser->window) {
        gtk_window_present(GTK_WINDOW(browser->window));
        return;
    }

    browser->window = gtk_application_window_new(app);
    gtk_window_set_default_size(GTK_WINDOW(browser->window), 1280, 820);
    gtk_window_set_title(GTK_WINDOW(browser->window), "Search");
    g_signal_connect(browser->window, "close-request", G_CALLBACK(window_close), browser);

    GtkWidget *root = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_window_set_child(GTK_WINDOW(browser->window), root);
    GtkWidget *header = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    gtk_widget_set_margin_top(header, 8);
    gtk_widget_set_margin_bottom(header, 8);
    gtk_widget_set_margin_start(header, 10);
    gtk_widget_set_margin_end(header, 10);
    gtk_box_append(GTK_BOX(root), header);

    GtkWidget *back = gtk_button_new_from_icon_name("go-previous-symbolic");
    GtkWidget *forward = gtk_button_new_from_icon_name("go-next-symbolic");
    GtkWidget *reload = gtk_button_new_from_icon_name("view-refresh-symbolic");
    GtkWidget *add = gtk_button_new_from_icon_name("tab-new-symbolic");
    GtkWidget *bookmark = gtk_button_new_from_icon_name("starred-symbolic");
    GtkWidget *bookmarks = gtk_button_new_from_icon_name("user-bookmarks-symbolic");
    GtkWidget *history = gtk_button_new_from_icon_name("document-open-recent-symbolic");
    GtkWidget *downloads = gtk_button_new_from_icon_name("folder-download-symbolic");
    GtkWidget *reader = gtk_button_new_from_icon_name("view-readermode-symbolic");
    GtkWidget *hide_element = gtk_button_new_from_icon_name("view-reveal-symbolic");
    gtk_widget_set_tooltip_text(bookmark, "Bookmark this page");
    gtk_widget_set_tooltip_text(bookmarks, "Show bookmarks");
    gtk_widget_set_tooltip_text(history, "Show history");
    gtk_widget_set_tooltip_text(downloads, "Downloads");
    gtk_widget_set_tooltip_text(reader, "Reader mode");
    gtk_widget_set_tooltip_text(hide_element, "Hide an element");
    gtk_box_append(GTK_BOX(header), back);
    gtk_box_append(GTK_BOX(header), forward);
    gtk_box_append(GTK_BOX(header), reload);

    browser->address = gtk_entry_new();
    gtk_widget_set_hexpand(browser->address, TRUE);
    gtk_entry_set_placeholder_text(GTK_ENTRY(browser->address), "Search or enter address");
    gtk_box_append(GTK_BOX(header), browser->address);
    gtk_box_append(GTK_BOX(header), bookmark);
    gtk_box_append(GTK_BOX(header), bookmarks);
    gtk_box_append(GTK_BOX(header), history);
    gtk_box_append(GTK_BOX(header), downloads);
    gtk_box_append(GTK_BOX(header), reader);
    gtk_box_append(GTK_BOX(header), hide_element);
    gtk_box_append(GTK_BOX(header), add);

    browser->tabs = gtk_notebook_new();
    gtk_notebook_set_scrollable(GTK_NOTEBOOK(browser->tabs), TRUE);
    gtk_notebook_set_show_border(GTK_NOTEBOOK(browser->tabs), FALSE);
    gtk_widget_set_vexpand(browser->tabs, TRUE);
    gtk_box_append(GTK_BOX(root), browser->tabs);

    browser->status = gtk_label_new("Ready");
    gtk_widget_set_halign(browser->status, GTK_ALIGN_START);
    gtk_widget_set_margin_start(browser->status, 10);
    gtk_widget_set_margin_top(browser->status, 4);
    gtk_widget_set_margin_bottom(browser->status, 4);
    gtk_box_append(GTK_BOX(root), browser->status);

    g_signal_connect(back, "clicked", G_CALLBACK(go_back), browser);
    g_signal_connect(forward, "clicked", G_CALLBACK(go_forward), browser);
    g_signal_connect(reload, "clicked", G_CALLBACK(reload_page), browser);
    g_signal_connect(add, "clicked", G_CALLBACK(new_tab), browser);
    g_signal_connect(bookmark, "clicked", G_CALLBACK(add_bookmark), browser);
    g_signal_connect(bookmarks, "clicked", G_CALLBACK(show_bookmarks), browser);
    g_signal_connect(history, "clicked", G_CALLBACK(show_history), browser);
    g_signal_connect(downloads, "clicked", G_CALLBACK(show_downloads), browser);
    g_signal_connect(reader, "clicked", G_CALLBACK(open_reader), browser);
    g_signal_connect(hide_element, "clicked", G_CALLBACK(show_element_hider), browser);
    g_signal_connect(browser->address, "activate", G_CALLBACK(address_activate), browser);
    g_signal_connect(browser->tabs, "switch-page", G_CALLBACK(switch_tab), browser);

    GtkEventController *keys = gtk_event_controller_key_new();
    g_signal_connect(keys, "key-pressed", G_CALLBACK(key_pressed), browser);
    gtk_widget_add_controller(browser->window, keys);

    g_signal_connect(webkit_web_context_get_default(), "download-started",
                     G_CALLBACK(download_started), browser);
    restore_session(browser);
    gtk_window_present(GTK_WINDOW(browser->window));
}

int main(int argc, char **argv) {
    Browser browser = {0};
    browser.state = g_key_file_new();
    char *data_dir = g_build_filename(g_get_user_data_dir(), "search-linux", NULL);
    g_mkdir_with_parents(data_dir, 0700);
    browser.state_path = g_build_filename(data_dir, "state.ini", NULL);
    g_key_file_load_from_file(browser.state, browser.state_path, G_KEY_FILE_KEEP_COMMENTS, NULL);
    g_free(data_dir);

    browser.app = gtk_application_new(APP_ID, G_APPLICATION_DEFAULT_FLAGS);
    g_signal_connect(browser.app, "activate", G_CALLBACK(activate), &browser);
    int status = g_application_run(G_APPLICATION(browser.app), argc, argv);
    save_session(&browser);
    g_object_unref(browser.app);
    g_key_file_unref(browser.state);
    g_free(browser.state_path);
    return status;
}
