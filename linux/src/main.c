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
} Browser;

static char *normalise_address(const char *input) {
    char *trimmed = g_strdup(input ? input : "");
    g_strstrip(trimmed);

    if (*trimmed == '\0') {
        g_free(trimmed);
        return g_strdup("about:blank");
    }

    if (g_str_has_prefix(trimmed, "about:") ||
        g_str_has_prefix(trimmed, "file://") ||
        g_str_has_prefix(trimmed, "http://") ||
        g_str_has_prefix(trimmed, "https://")) {
        return trimmed;
    }

    if (strchr(trimmed, ' ') != NULL || !strchr(trimmed, '.')) {
        char *escaped = g_uri_escape_string(trimmed, NULL, FALSE);
        char *url = g_strconcat(SEARCH_URL, escaped, NULL);
        g_free(escaped);
        g_free(trimmed);
        return url;
    }

    char *url = g_strconcat("https://", trimmed, NULL);
    g_free(trimmed);
    return url;
}

static WebKitWebView *current_view(Browser *browser) {
    GtkWidget *page = gtk_notebook_get_nth_page(
        GTK_NOTEBOOK(browser->tabs),
        gtk_notebook_get_current_page(GTK_NOTEBOOK(browser->tabs))
    );
    if (!page) return NULL;
    return WEBKIT_WEB_VIEW(page);
}

static void update_address(WebKitWebView *view, GParamSpec *pspec, Browser *browser) {
    (void)pspec;
    if (view != current_view(browser)) return;
    const char *uri = webkit_web_view_get_uri(view);
    gtk_editable_set_text(GTK_EDITABLE(browser->address), uri ? uri : "");
}

static void update_title(WebKitWebView *view, GParamSpec *pspec, Browser *browser) {
    (void)pspec;
    if (view != current_view(browser)) return;
    const char *title = webkit_web_view_get_title(view);
    const char *uri = webkit_web_view_get_uri(view);
    gtk_window_set_title(GTK_WINDOW(browser->window),
                         title && *title ? title : (uri ? uri : "Search"));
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
    gtk_widget_grab_focus(GTK_WIDGET(current_view(browser)));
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

static void add_tab(Browser *browser, const char *uri) {
    WebKitWebView *view = WEBKIT_WEB_VIEW(webkit_web_view_new());
    gtk_widget_set_hexpand(GTK_WIDGET(view), TRUE);
    gtk_widget_set_vexpand(GTK_WIDGET(view), TRUE);

    GtkWidget *label = gtk_label_new("New tab");
    gint page = gtk_notebook_append_page(GTK_NOTEBOOK(browser->tabs),
                                         GTK_WIDGET(view), label);
    gtk_notebook_set_tab_reorderable(GTK_NOTEBOOK(browser->tabs),
                                     GTK_WIDGET(view), TRUE);
    gtk_notebook_set_current_page(GTK_NOTEBOOK(browser->tabs), page);

    g_signal_connect(view, "notify::uri", G_CALLBACK(update_address), browser);
    g_signal_connect(view, "notify::title", G_CALLBACK(update_title), browser);
    webkit_web_view_load_uri(view, uri ? uri : "about:blank");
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
    gtk_box_append(GTK_BOX(header), back);
    gtk_box_append(GTK_BOX(header), forward);
    gtk_box_append(GTK_BOX(header), reload);

    browser->address = gtk_entry_new();
    gtk_widget_set_hexpand(browser->address, TRUE);
    gtk_entry_set_placeholder_text(GTK_ENTRY(browser->address),
                                   "Search or enter address");
    gtk_box_append(GTK_BOX(header), browser->address);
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
    g_signal_connect(browser->address, "activate",
                     G_CALLBACK(address_activate), browser);
    g_signal_connect(browser->tabs, "switch-page",
                     G_CALLBACK(switch_tab), browser);

    add_tab(browser, "https://duckduckgo.com");
    gtk_window_present(GTK_WINDOW(browser->window));
}

int main(int argc, char **argv) {
    Browser browser = {0};
    browser.app = gtk_application_new(APP_ID, G_APPLICATION_DEFAULT_FLAGS);
    g_signal_connect(browser.app, "activate", G_CALLBACK(activate), &browser);
    int status = g_application_run(G_APPLICATION(browser.app), argc, argv);
    g_object_unref(browser.app);
    return status;
}
