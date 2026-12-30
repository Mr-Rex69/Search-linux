#include <gtk/gtk.h>
#include <glib/gstdio.h>
#include <string.h>
#include <webkit/webkit.h>
#include <libsoup/soup.h>
#include <json-glib/json-glib.h>
#include "passwords.h"
#include "filters.h"
#include "userscripts.h"
#include "bookmarks.h"
#include "tab_sidebar.h"
#include "tab_session.h"
#include "tab_sleep.h"
#include "config.h"
#include "extensions_runtime.h"
#include "extensions.h"

#define APP_ID "com.mrrex.SearchLinux"
#include "address.h"
#include "omnibox.h"
#include "split_view.h"
#include "spaces.h"
#include "space_panel.h"
#include "home_page.h"
#include "site_card.h"
#include "curtain.h"
#include "element_rules.h"

#include "preferences.h"
#include "downloads.h"
#include "links.h"
#include "link_preview.h"
#include "shortcuts.h"

typedef struct {
    char *name;
    char *path;
    char *filter_id;
    WebKitUserContentFilter *filter;
    gboolean enabled;
    guint accepted;
    guint skipped;
    GtkWidget *row;
} ImportedFilter;

typedef struct Browser Browser;
struct Browser {
    /* The first instance owns profile services until application shutdown.
     * Window callbacks can still finish after their GTK widgets close. */
    Browser *profile;
    GPtrArray *windows;
    Browser *downloads_owner;
    gboolean quitting;
    GtkApplication *app;
    GtkWidget *window;
    GtkWidget *tabs;
    Omnibox omnibox;
    HomePage home;
    SiteCard card;
    LinkPreview preview;
    GtkWidget *address;
    GtkWidget *address_text;
    GtkWidget *address_icon;
    GtkWidget *unfold;
    GtkWidget *switch_layout;
    gboolean folded;
    GtkWidget *layout;
    GtkWidget *controls;
    GtkWidget *top_add;
    GtkWidget *nav;
    GtkWidget *search;
    GtkWidget *side_add;
    GtkWidget *side_add_text;
    GtkWidget *edge;
    GtkWidget *root;
    int resize_start;
    int resize_width;
    gboolean top;
    TabSidebar sidebar;
    GtkWidget *status;
    guint status_timeout;
    GtkWidget *find_bar;
    GtkWidget *find_entry;
    char *state_path;
    char *data_dir;
    char *profile_name;
    WebKitNetworkSession *network_session;
    GKeyFile *state;
    Spaces *spaces;
    SpacePanel space_panel;
    GHashTable *space_sessions;
    GQueue pending_cleanup;
    GHashTable *attempted_cleanup;
    gboolean restoring;
    WebKitUserContentFilterStore *filter_store;
    WebKitUserContentFilter *content_filter;
    gboolean filters_prepared;
    GQueue closed_tabs;
    guint64 selection_count;
    guint save_timeout;
    guint sleep_timeout;
    GtkWidget *foreground_page;
    gboolean closing;
    SoupSession *http_session;
    GPtrArray *filter_entries;
    char *filter_lists_path;
    SplitView split;
    Downloads downloads;
    gboolean allow_popups;
    char *search_engine;
    char *homepage;
    gboolean use_homepage_new_tabs;
    char *startup_mode;
    char *userscripts_path;
    char *extensions_path;
    ShortcutMap shortcuts;
    GtkWidget *layout_items[3];
    GtkWindow *preferences;
    GtkWidget *filters_window;
    int next_tab_id;
    GHashTable *extension_backgrounds;
};

/* A notebook page lives for the lifetime of a tab. A WebKit view is only
 * attached when needed, so restoring background tabs makes no requests. */
typedef struct {
    Browser *browser;
    SessionTab *state;
    GtkWidget *page;
    GtkWidget *title;
    GtkWidget *pin;
    GtkWidget *icon;
    gboolean muted;
    WebKitWebView *view;
    int id;
    TabSleep sleep;
    GKeyFile *private_settings;
    char *site_group;
    gboolean filters_off;
    gboolean waiting_for_filter;
    int preview_parent;
    gboolean preview_parked;
} BrowserTab;

static const TabActions tab_actions;
static BrowserTab *tab_for_page(GtkWidget *page) {
    return page ? g_object_get_data(G_OBJECT(page), "browser-tab") : NULL;
}

static BrowserTab *tab_for_view(WebKitWebView *view) {
    return view ? g_object_get_data(G_OBJECT(view), "browser-tab") : NULL;
}

static BrowserTab *tab_at(Browser *browser, int index) {
    return tab_for_page(gtk_notebook_get_nth_page(GTK_NOTEBOOK(browser->tabs), index));
}

static gboolean tab_in_space(const BrowserTab *tab) {
    return tab && !tab->preview_parent &&
        g_strcmp0(tab->state->space_id, tab->browser->spaces->active->id) == 0;
}

/* Notebook indices also count parked tabs. Shortcuts and menus use the
 * visible order, and a negative index means the last visible tab. */
static BrowserTab *visible_tab(Browser *browser, int index) {
    int count = gtk_notebook_get_n_pages(GTK_NOTEBOOK(browser->tabs));
    BrowserTab *last = NULL;
    for (int i = 0; i < count; i++) {
        BrowserTab *tab = tab_at(browser, i);
        if (!tab_in_space(tab)) continue;
        last = tab;
        if (index == 0) return tab;
        if (index > 0) index--;
    }
    return index < 0 ? last : NULL;
}

static BrowserTab *current_tab(Browser *browser) {
    int index = gtk_notebook_get_current_page(GTK_NOTEBOOK(browser->tabs));
    return index >= 0 ? tab_at(browser, index) : NULL;
}

static WebKitWebView *current_view(Browser *browser) {
    BrowserTab *tab = current_tab(browser);
    return tab ? tab->view : NULL;
}

static BrowserTab *front_tab(Browser *browser) {
    BrowserTab *peek = tab_for_view(link_preview_view(&browser->preview));
    return peek ? peek : current_tab(browser);
}

static WebKitWebView *front_view(Browser *browser) {
    BrowserTab *tab = front_tab(browser);
    return tab ? tab->view : NULL;
}

static int tab_position(BrowserTab *tab) {
    return gtk_notebook_page_num(GTK_NOTEBOOK(tab->browser->tabs), tab->page);
}

static BrowserTab *tab_by_id(Browser *browser, int id) {
    int count = gtk_notebook_get_n_pages(GTK_NOTEBOOK(browser->tabs));
    for (int i = 0; i < count; i++) {
        BrowserTab *tab = tab_at(browser, i);
        if (tab->id == id && tab_in_space(tab)) return tab;
    }
    return NULL;
}

static void select_tab(BrowserTab *tab) {
    if (!tab_in_space(tab)) return;
    int index = tab_position(tab);
    if (index >= 0) gtk_notebook_set_current_page(GTK_NOTEBOOK(tab->browser->tabs), index);
}

static void free_tab(gpointer data) {
    BrowserTab *tab = data;
    if (tab->view) {
        g_object_set_data(G_OBJECT(tab->view), "browser-tab", NULL);
        g_signal_handlers_disconnect_by_data(tab->view, tab->browser);
        g_object_remove_weak_pointer(G_OBJECT(tab->view), (gpointer *)&tab->view);
    }
    tab_sleep_clear(&tab->sleep);
    g_clear_pointer(&tab->private_settings, g_key_file_unref);
    g_free(tab->site_group);
    session_tab_free(tab->state);
    g_free(tab);
}

static void navigate(Browser *browser, const char *text);
static void add_tab_full(Browser *browser, const char *uri, gboolean private_tab);
static BrowserTab *open_tab(Browser *browser, const SessionTab *state, gboolean active);
static BrowserTab *open_tab_shell(Browser *browser, const SessionTab *state, gboolean active, int parent);
static void ensure_view(BrowserTab *tab);
static void present_space(Browser *browser, BrowserTab *preferred);
static void create_view(BrowserTab *tab, WebKitWebView *related);
static gboolean join_split(BrowserTab *active, BrowserTab *next);
static gboolean view_is_private(WebKitWebView *view);
static void set_tab_pinned(BrowserTab *tab, gboolean pinned);
static void apply_custom_filters(Browser *browser, WebKitUserContentManager *manager);
static void apply_user_scripts(Browser *browser, WebKitUserContentManager *manager, gboolean private_tab);
static void import_userscript_clicked(GtkButton *button, Browser *browser);
static void download_started(WebKitNetworkSession *session, WebKitDownload *download,
                             Browser *browser);

static Browser *active_browser(Browser *browser) {
    Browser *profile = browser->profile;
    GtkWindow *focus = gtk_application_get_active_window(profile->app);
    Browser *last = NULL;
    for (guint i = 0; i < profile->windows->len; i++) {
        Browser *candidate = g_ptr_array_index(profile->windows, i);
        if (candidate->closing || !candidate->window) continue;
        if (candidate->window == GTK_WIDGET(focus)) return candidate;
        last = candidate;
    }
    return last;
}

static void new_window(GtkButton *button, Browser *browser);
static void quit_browser(GtkButton *button, Browser *browser);

static gboolean write_window(Browser *browser, guint index) {
    gboolean regular = FALSE;
    g_autoptr(GPtrArray) tabs = g_ptr_array_new();
    GtkNotebook *notebook = GTK_NOTEBOOK(browser->tabs);
    int pages = gtk_notebook_get_n_pages(notebook);
    guint selected = 0;
    BrowserTab *active = current_tab(browser);
    for (int i = 0; i < pages; i++) {
        BrowserTab *tab = tab_at(browser, i);
        if (tab->preview_parent) continue;
        if (tab == active) selected = tabs->len;
        if (!tab->state->private_tab) regular = TRUE;
        g_ptr_array_add(tabs, tab->state);
    }
    if (!regular) return FALSE;
    tab_session_write_window(browser->state, index, tabs, selected, browser->spaces->active->id);
    return TRUE;
}

static void queue_space_cleanup(Browser *profile);

static gboolean flush_session(gpointer data) {
    Browser *profile = ((Browser *)data)->profile;
    profile->save_timeout = 0;
    Browser *active = active_browser(profile);
    if (!active) return G_SOURCE_REMOVE;
    spaces_write(active->spaces, profile->state);
    guint count = write_window(active, 0) ? 1 : 0;
    for (guint i = 0; i < profile->windows->len; i++) {
        Browser *other = g_ptr_array_index(profile->windows, i);
        if (other == active || other->closing || !other->window) continue;
        if (write_window(other, count)) count++;
    }
    if (!count) {
        g_autoptr(GPtrArray) empty = g_ptr_array_new();
        tab_session_write(profile->state, empty, 0);
    }
    tab_session_finish_windows(profile->state, MAX(1, count));
    g_autoptr(GError) error = NULL;
    if (!g_key_file_save_to_file(profile->state, profile->state_path, &error))
        g_warning("Could not save browser state: %s", error->message);
    else queue_space_cleanup(profile);
    return G_SOURCE_REMOVE;
}

static void save_session(Browser *browser) {
    if (!browser->state || !browser->tabs || browser->restoring || browser->closing) return;
    /* One writer for all windows sharing the profile, including when the
     * original window has closed and only a later one is still open. */
    Browser *profile = browser->profile;
    if (!profile->quitting && !profile->save_timeout)
        profile->save_timeout = g_timeout_add(250, flush_session, profile);
}

static char *site_zoom_key(WebKitWebView *view) {
    if (!view || view_is_private(view)) return NULL;
    const char *uri = webkit_web_view_get_uri(view);
    if (!uri) return NULL;
    GUri *parsed = g_uri_parse(uri, G_URI_FLAGS_NONE, NULL);
    if (!parsed) return NULL;
    const char *host = g_uri_get_host(parsed);
    if (!host || !*host) {
        g_uri_unref(parsed);
        return NULL;
    }
    char *normalized_host = g_ascii_strdown(host, -1);
    int port = g_uri_get_port(parsed);
    char *key = port > 0
        ? g_strdup_printf("%s:%d", normalized_host, port)
        : g_strdup(normalized_host);
    g_free(normalized_host);
    g_uri_unref(parsed);
    return key;
}

static void apply_saved_site_zoom(Browser *browser, WebKitWebView *view) {
    char *key = site_zoom_key(view);
    if (!key) return;
    if (!g_key_file_has_key(browser->state, "site-zoom", key, NULL)) {
        webkit_web_view_set_zoom_level(view, 1.0);
    } else {
        double zoom = g_key_file_get_double(browser->state, "site-zoom", key, NULL);
        webkit_web_view_set_zoom_level(view, CLAMP(zoom, 0.3, 3.0));
    }
    g_free(key);
}

static void save_site_zoom(Browser *browser, WebKitWebView *view) {
    char *key = site_zoom_key(view);
    if (!key) return;
    g_key_file_set_double(browser->state, "site-zoom", key,
                          webkit_web_view_get_zoom_level(view));
    g_free(key);
    save_session(browser);
}

static GKeyFile *tab_settings(BrowserTab *tab) {
    return tab->state->private_tab ? tab->private_settings : tab->browser->state;
}

static gboolean site_option(BrowserTab *tab, const char *key) {
    return tab->site_group && g_key_file_get_boolean(tab_settings(tab), tab->site_group, key, NULL);
}

static void refresh_view_filters(BrowserTab *tab) {
    if (!tab || !tab->view) return;
    WebKitUserContentManager *manager = webkit_web_view_get_user_content_manager(tab->view);
    webkit_user_content_manager_remove_all_filters(manager);
    if (tab->filters_off) return;
    if (tab->browser->profile->content_filter)
        webkit_user_content_manager_add_filter(manager, tab->browser->profile->content_filter);
    apply_custom_filters(tab->browser, manager);
}

/* Host options follow the top-level navigation. Private tabs have an
 * independent, in-memory key file for the lifetime of the tab. */
static void apply_site_options(BrowserTab *tab, gboolean force) {
    g_autofree char *group = site_group_for_uri(tab->state->uri);
    if (!force && g_strcmp0(tab->site_group, group) == 0) return;
    g_free(tab->site_group);
    tab->site_group = g_steal_pointer(&group);
    curtain_apply(tab->view, tab_settings(tab), tab->site_group, tab->state->uri);
    gboolean disabled = site_option(tab, "filters-off");
    if (force || tab->filters_off != disabled) {
        tab->filters_off = disabled;
        refresh_view_filters(tab);
    }
    WebKitSettings *settings = webkit_web_view_get_settings(tab->view);
    webkit_settings_set_media_playback_requires_user_gesture(settings,
        tab->site_group && !site_option(tab, "autoplay"));
}

static void show_address(Browser *browser, const char *uri) {
    gboolean blank = !uri || g_str_equal(uri, "about:blank");
    g_autofree char *site = address_site(uri);
    gtk_label_set_text(GTK_LABEL(browser->address_text),
                       blank ? "Search or enter address" : (site ? site : uri));
    gtk_widget_set_tooltip_text(browser->address, blank ? "Enter address" : uri);
    BrowserTab *tab = current_tab(browser);
    gtk_image_set_from_icon_name(GTK_IMAGE(browser->address_icon),
        tab && tab->state->private_tab ? "view-conceal-symbolic" : "system-search-symbolic");
}

static void refresh_tab_label(BrowserTab *tab) {
    SessionTab *state = tab->state;
    const char *fallback = g_str_equal(state->uri, "about:blank") ? "New tab" : state->uri;
    const char *name = state->title && *state->title ? state->title : fallback;
    g_autofree char *display = g_strconcat(tab->sleep.snapshot ? "☾  " : "",
        state->private_tab ? "Private · " : "",
        state->group ? state->group : "", state->group ? " · " : "", name, NULL);
    gtk_label_set_text(GTK_LABEL(tab->title), display);
    if (tab == current_tab(tab->browser))
        gtk_window_set_title(GTK_WINDOW(tab->browser->window),
            state->title && *state->title ? state->title : "Search");
}

static void update_home(Browser *browser, gboolean refresh) {
    BrowserTab *tab = current_tab(browser);
    if (!tab || !tab->view || browser->closing) return;
    gboolean blank = browser->home.active && g_str_equal(tab->state->uri, "about:blank")
        && (!tab->state->title || !*tab->state->title)
        && !split_view_contains(&browser->split, GTK_WIDGET(tab->view));
    if (!refresh && blank == gtk_widget_get_visible(browser->home.root)) return;
    WebKitFaviconDatabase *icons = NULL;
    if (blank && !tab->state->private_tab) {
        WebKitNetworkSession *session = webkit_web_view_get_network_session(tab->view);
        icons = webkit_website_data_manager_get_favicon_database(
            webkit_network_session_get_website_data_manager(session));
    }
    home_page_present(&browser->home, blank, tab->state->private_tab, icons);
}

static void save_home(gpointer data) {
    Browser *browser = data;
    if (browser->closing) return;
    GPtrArray *windows = browser->profile->windows;
    for (guint i = 0; i < windows->len; i++) {
        Browser *other = g_ptr_array_index(windows, i);
        if (other->closing) continue;
        if (other != browser) home_page_apply(&other->home);
        update_home(other, TRUE);
    }
    save_session(browser);
}

static void home_navigate(gpointer data, const char *url) {
    Browser *browser = data;
    navigate(browser, url);
    if (current_view(browser)) gtk_widget_grab_focus(GTK_WIDGET(current_view(browser)));
}

static void customize_home(GtkButton *button, Browser *browser) {
    (void)button;
    if (view_is_private(current_view(browser))) {
        gtk_label_set_text(GTK_LABEL(browser->status), "Customize new tabs from a regular tab");
        return;
    }
    home_settings_show(&browser->home);
}

static void update_address(WebKitWebView *view, GParamSpec *pspec, Browser *browser) {
    (void)pspec;
    BrowserTab *tab = tab_for_view(view);
    const char *uri = webkit_web_view_get_uri(view);
    if (!tab || !uri || browser->closing) return;
    if (g_strcmp0(tab->state->uri, uri) != 0) {
        if (view == current_view(browser)) gtk_menu_button_popdown(GTK_MENU_BUTTON(browser->card.button));
        g_free(tab->state->uri);
        tab->state->uri = g_strdup(uri);
        g_clear_pointer(&tab->state->title, g_free);
    }
    tab->waiting_for_filter = FALSE;
    apply_site_options(tab, FALSE);
    apply_saved_site_zoom(browser, view);
    if (view == current_view(browser)) {
        show_address(browser, uri);
        update_home(browser, FALSE);
    }
    refresh_tab_label(tab);
    if (tab->preview_parent) link_preview_update(&browser->preview, view);
    else if (!view_is_private(view) && !g_key_file_get_boolean(browser->state, "settings", "pause-history", NULL))
        history_visit(browser->state, uri);
    save_session(browser);
}

static void update_title(WebKitWebView *view, GParamSpec *pspec, Browser *browser) {
    (void)pspec;
    BrowserTab *tab = tab_for_view(view);
    if (!tab || browser->closing) return;
    const char *title = webkit_web_view_get_title(view);
    g_free(tab->state->title);
    tab->state->title = title && *title ? g_strdup(title) : NULL;
    if (tab->preview_parent) link_preview_update(&browser->preview, view);
    else if (!tab->state->private_tab && !g_key_file_get_boolean(browser->state, "settings", "pause-history", NULL))
        history_set_title(browser->state, tab->state->uri, title);
    if (view == current_view(browser)) update_home(browser, FALSE);
    refresh_tab_label(tab);
    save_session(browser);
}

typedef struct {
    Browser *browser;
    char *group;
} SavedListContext;

static void remove_saved_uri(SavedListContext *context, const char *uri) {
    gsize count = 0, title_count = 0;
    char **items = g_key_file_get_string_list(context->browser->state,
        context->group, "items", &count, NULL);
    char **titles = g_key_file_get_string_list(context->browser->state,
        context->group, "titles", &title_count, NULL);
    GPtrArray *kept = g_ptr_array_new_with_free_func(g_free);
    GPtrArray *kept_titles = g_ptr_array_new_with_free_func(g_free);
    for (gsize i = 0; items && i < count; i++) {
        if (g_strcmp0(items[i], uri) != 0) {
            g_ptr_array_add(kept, g_strdup(items[i]));
            g_ptr_array_add(kept_titles, g_strdup(i < title_count && titles[i]
                ? titles[i] : items[i]));
        }
    }
    if (kept->len) {
        g_key_file_set_string_list(context->browser->state, context->group,
            "items", (const gchar * const *)kept->pdata, kept->len);
        g_key_file_set_string_list(context->browser->state, context->group,
            "titles", (const gchar * const *)kept_titles->pdata, kept_titles->len);
    } else {
        g_key_file_remove_key(context->browser->state, context->group, "items", NULL);
        g_key_file_remove_key(context->browser->state, context->group, "titles", NULL);
    }
    g_strfreev(items); g_strfreev(titles);
    g_ptr_array_unref(kept); g_ptr_array_unref(kept_titles);
    save_session(context->browser);
}

static gboolean saved_row_filter(GtkListBoxRow *row, gpointer user_data) {
    SavedListContext *context = user_data;
    GtkWidget *box = gtk_list_box_row_get_child(row);
    GtkWidget *label = box ? gtk_widget_get_first_child(box) : NULL;
    const char *display = label ? gtk_label_get_text(GTK_LABEL(label)) : "";
    const char *uri = g_object_get_data(G_OBJECT(row), "saved-uri");
    GtkWidget *list = gtk_widget_get_parent(GTK_WIDGET(row));
    GtkWidget *search = list ? g_object_get_data(G_OBJECT(list), "saved-search") : NULL;
    const char *query = search
        ? gtk_editable_get_text(GTK_EDITABLE(search)) : "";
    if (!query || !*query) return TRUE;
    char *folded_display = g_utf8_casefold(display, -1);
    char *folded_uri = g_utf8_casefold(uri ? uri : "", -1);
    char *folded_query = g_utf8_casefold(query, -1);
    gboolean visible = strstr(folded_display, folded_query) != NULL ||
                       strstr(folded_uri, folded_query) != NULL;
    g_free(folded_display);
    g_free(folded_uri);
    g_free(folded_query);
    (void)context;
    return visible;
}

static void saved_search_changed(GtkSearchEntry *entry, GtkListBox *list) {
    (void)entry;
    gtk_list_box_invalidate_filter(list);
}

static void saved_remove_clicked(GtkButton *button, gpointer user_data) {
    (void)button;
    GtkListBoxRow *row = GTK_LIST_BOX_ROW(user_data);
    GtkWidget *list = gtk_widget_get_parent(GTK_WIDGET(row));
    SavedListContext *context = list
        ? g_object_get_data(G_OBJECT(list), "saved-context") : NULL;
    const char *uri = g_object_get_data(G_OBJECT(row), "saved-uri");
    if (!context || !uri) return;
    char *uri_copy = g_strdup(uri);
    remove_saved_uri(context, uri_copy);
    gtk_list_box_remove(GTK_LIST_BOX(list), GTK_WIDGET(row));
    g_free(uri_copy);
}

static void saved_row_activated(GtkListBox *list, GtkListBoxRow *row,
                                Browser *browser) {
    (void)list;
    const char *uri = g_object_get_data(G_OBJECT(row), "saved-uri");
    if (!uri) return;
    navigate(browser, uri);
    if (current_view(browser)) gtk_widget_grab_focus(GTK_WIDGET(current_view(browser)));
}

static void clear_saved_items(GtkButton *button, gpointer user_data) {
    (void)button;
    GtkListBox *list = GTK_LIST_BOX(user_data);
    SavedListContext *context =
        g_object_get_data(G_OBJECT(list), "saved-context");
    if (!context) return;
    g_key_file_remove_key(context->browser->state, context->group, "items", NULL);
    g_key_file_remove_key(context->browser->state, context->group, "titles", NULL);
    save_session(context->browser);
    GtkWidget *child = gtk_widget_get_first_child(GTK_WIDGET(list));
    while (child) {
        GtkWidget *next = gtk_widget_get_next_sibling(child);
        gtk_list_box_remove(list, child);
        child = next;
    }
    gtk_label_set_text(GTK_LABEL(context->browser->status),
        g_strcmp0(context->group, "history") == 0
            ? "Browsing history cleared" : "Bookmarks cleared");
}

static void saved_context_free(gpointer data) {
    SavedListContext *context = data;
    if (!context) return;
    g_free(context->group);
    g_free(context);
}


static char **bookmark_folders_load(Browser *browser, gsize *count);

typedef struct {
    Browser *browser;
    GtkWidget *window;
    GtkWidget *entry;
    GtkWidget *title_entry;
    GtkWidget *row;
    GtkWidget *list;
    char *folder;
    char *old_url;
} BookmarkEntryContext;

static char *bookmark_folder_from_group(Browser *browser, const char *group) {
    gsize count = 0;
    char **names = bookmark_folders_load(browser, &count);
    char *found = NULL;
    for (gsize i = 0; names && i < count; i++) {
        char *candidate = bookmark_group_name(names[i]);
        if (g_strcmp0(candidate, group) == 0) found = g_strdup(names[i]);
        g_free(candidate);
        if (found) break;
    }
    g_strfreev(names);
    return found;
}

static void bookmark_entry_edit_finish(GtkButton *button, gpointer user_data) {
    BookmarkEntryContext *context = user_data;
    if (GPOINTER_TO_INT(g_object_get_data(G_OBJECT(button), "accept"))) {
        const char *raw = gtk_editable_get_text(GTK_EDITABLE(context->entry));
        GError *error = NULL;
        if (bookmark_entry_update(context->browser->state, context->folder,
                                  context->old_url, raw, &error)) {
            char *clean = g_strdup(raw);
            g_strstrip(clean);
            GtkWidget *row_box = gtk_list_box_row_get_child(GTK_LIST_BOX_ROW(context->row));
            GtkWidget *label = gtk_widget_get_first_child(row_box);
            gtk_label_set_text(GTK_LABEL(label), clean);
            g_object_set_data_full(G_OBJECT(context->row), "saved-uri",
                                   g_strdup(clean), g_free);
            const char *new_title = gtk_editable_get_text(GTK_EDITABLE(context->title_entry));
            GError *title_error = NULL;
            if (!bookmark_entry_set_title(context->browser->state, context->folder,
                                          clean, new_title, &title_error)) {
                gtk_label_set_text(GTK_LABEL(context->browser->status),
                    title_error ? title_error->message : "URL updated; title could not be saved");
            }
            g_clear_error(&title_error);
            save_session(context->browser);
            gtk_label_set_text(GTK_LABEL(context->browser->status), "Bookmark updated");
            g_free(clean);
        } else {
            gtk_label_set_text(GTK_LABEL(context->browser->status),
                error ? error->message : "Could not update bookmark");
        }
        g_clear_error(&error);
    }
    gtk_window_destroy(GTK_WINDOW(context->window));
    g_free(context->folder); g_free(context->old_url); g_free(context);
}

static void bookmark_entry_edit_clicked(GtkButton *button, gpointer user_data) {
    (void)user_data;
    GtkWidget *row_box = gtk_widget_get_parent(GTK_WIDGET(button));
    GtkWidget *row = row_box ? gtk_widget_get_parent(row_box) : NULL;
    GtkWidget *list = row ? gtk_widget_get_parent(row) : NULL;
    SavedListContext *saved = list ? g_object_get_data(G_OBJECT(list), "saved-context") : NULL;
    const char *old_url = row ? g_object_get_data(G_OBJECT(row), "saved-uri") : NULL;
    if (!saved || !old_url) return;
    char *folder = bookmark_folder_from_group(saved->browser, saved->group);
    if (!folder) return;
    GtkWidget *window = gtk_window_new();
    gtk_window_set_title(GTK_WINDOW(window), "Edit bookmark URL");
    gtk_window_set_default_size(GTK_WINDOW(window), 460, 140);
    gtk_window_set_transient_for(GTK_WINDOW(window), GTK_WINDOW(saved->browser->window));
    gtk_window_set_destroy_with_parent(GTK_WINDOW(window), TRUE);
    gtk_window_set_modal(GTK_WINDOW(window), TRUE);
    GtkWidget *root = gtk_box_new(GTK_ORIENTATION_VERTICAL, 10);
    gtk_widget_set_margin_start(root, 14); gtk_widget_set_margin_end(root, 14);
    gtk_widget_set_margin_top(root, 14); gtk_widget_set_margin_bottom(root, 14);
    gtk_window_set_child(GTK_WINDOW(window), root);
    GtkWidget *entry = gtk_entry_new();
    gtk_editable_set_text(GTK_EDITABLE(entry), old_url);
    gtk_entry_set_placeholder_text(GTK_ENTRY(entry), "Bookmark URL");
    gtk_box_append(GTK_BOX(root), entry);
    GtkWidget *title_entry = gtk_entry_new();
    gtk_entry_set_placeholder_text(GTK_ENTRY(title_entry), "Bookmark title");
    gtk_box_append(GTK_BOX(root), title_entry);
    GtkWidget *actions = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_widget_set_halign(actions, GTK_ALIGN_END);
    GtkWidget *cancel = gtk_button_new_with_label("Cancel");
    GtkWidget *save = gtk_button_new_with_label("Save");
    gtk_box_append(GTK_BOX(actions), cancel); gtk_box_append(GTK_BOX(actions), save);
    gtk_box_append(GTK_BOX(root), actions);
    BookmarkEntryContext *context = g_new0(BookmarkEntryContext, 1);
    context->browser = saved->browser; context->window = window; context->entry = entry;
    context->title_entry = title_entry;
    context->row = row; context->list = list; context->folder = folder;
    char *group = bookmark_group_name(folder);
    gsize url_count = 0, title_count = 0;
    char **urls = g_key_file_get_string_list(saved->browser->state, group, "items", &url_count, NULL);
    char **titles = g_key_file_get_string_list(saved->browser->state, group, "titles", &title_count, NULL);
    for (gsize i = 0; urls && i < url_count; i++) {
        if (g_strcmp0(urls[i], old_url) == 0) {
            gtk_editable_set_text(GTK_EDITABLE(title_entry),
                i < title_count && titles[i] ? titles[i] : old_url);
            break;
        }
    }
    g_strfreev(urls); g_strfreev(titles); g_free(group);
    context->old_url = g_strdup(old_url);
    g_object_set_data(G_OBJECT(cancel), "accept", GINT_TO_POINTER(FALSE));
    g_object_set_data(G_OBJECT(save), "accept", GINT_TO_POINTER(TRUE));
    g_signal_connect(cancel, "clicked", G_CALLBACK(bookmark_entry_edit_finish), context);
    g_signal_connect(save, "clicked", G_CALLBACK(bookmark_entry_edit_finish), context);
    gtk_window_present(GTK_WINDOW(window));
}

static void bookmark_entry_move_finish(GtkButton *button, gpointer user_data) {
    BookmarkEntryContext *context = user_data;
    if (GPOINTER_TO_INT(g_object_get_data(G_OBJECT(button), "accept"))) {
        GtkWidget *dropdown = g_object_get_data(G_OBJECT(context->window), "destination");
        GObject *selected = gtk_drop_down_get_selected_item(GTK_DROP_DOWN(dropdown));
        const char *destination = selected
            ? gtk_string_object_get_string(GTK_STRING_OBJECT(selected)) : NULL;
        GError *error = NULL;
        if (destination && bookmark_entry_move(context->browser->state,
                context->folder, destination, context->old_url, &error)) {
            save_session(context->browser);
            GtkWidget *parent = gtk_widget_get_parent(context->row);
            if (parent && GTK_IS_LIST_BOX(parent))
                gtk_list_box_remove(GTK_LIST_BOX(parent), context->row);
            gtk_label_set_text(GTK_LABEL(context->browser->status),
                               "Bookmark moved to another folder");
        } else {
            gtk_label_set_text(GTK_LABEL(context->browser->status),
                error ? error->message : "Choose a destination folder");
        }
        g_clear_error(&error);
    }
    gtk_window_destroy(GTK_WINDOW(context->window));
    g_free(context->folder); g_free(context->old_url); g_free(context);
}

static void bookmark_entry_move_clicked(GtkButton *button, gpointer user_data) {
    (void)user_data;
    GtkWidget *row_box = gtk_widget_get_parent(GTK_WIDGET(button));
    GtkWidget *row = row_box ? gtk_widget_get_parent(row_box) : NULL;
    GtkWidget *list = row ? gtk_widget_get_parent(row) : NULL;
    SavedListContext *saved = list ? g_object_get_data(G_OBJECT(list), "saved-context") : NULL;
    const char *url = row ? g_object_get_data(G_OBJECT(row), "saved-uri") : NULL;
    if (!saved || !url) return;
    char *folder = bookmark_folder_from_group(saved->browser, saved->group);
    if (!folder) return;
    gsize count = 0;
    char **names = bookmark_folders_load(saved->browser, &count);
    GPtrArray *destinations = g_ptr_array_new_with_free_func(g_free);
    for (gsize i = 0; names && i < count; i++)
        if (g_strcmp0(names[i], folder) != 0)
            g_ptr_array_add(destinations, g_strdup(names[i]));
    if (!destinations->len) {
        gtk_label_set_text(GTK_LABEL(saved->browser->status),
                           "Create another folder before moving this bookmark");
        g_ptr_array_unref(destinations); g_strfreev(names); g_free(folder); return;
    }
    g_ptr_array_add(destinations, NULL);
    GtkStringList *model = gtk_string_list_new((const char * const *)destinations->pdata);
    GtkWidget *window = gtk_window_new();
    gtk_window_set_title(GTK_WINDOW(window), "Move bookmark");
    gtk_window_set_default_size(GTK_WINDOW(window), 360, 150);
    gtk_window_set_transient_for(GTK_WINDOW(window), GTK_WINDOW(saved->browser->window));
    gtk_window_set_destroy_with_parent(GTK_WINDOW(window), TRUE);
    gtk_window_set_modal(GTK_WINDOW(window), TRUE);
    GtkWidget *root = gtk_box_new(GTK_ORIENTATION_VERTICAL, 10);
    gtk_widget_set_margin_start(root, 14); gtk_widget_set_margin_end(root, 14);
    gtk_widget_set_margin_top(root, 14); gtk_widget_set_margin_bottom(root, 14);
    gtk_window_set_child(GTK_WINDOW(window), root);
    GtkWidget *dropdown = gtk_drop_down_new(G_LIST_MODEL(model), NULL);
    gtk_drop_down_set_selected(GTK_DROP_DOWN(dropdown), 0);
    gtk_box_append(GTK_BOX(root), gtk_label_new("Move to folder:"));
    gtk_box_append(GTK_BOX(root), dropdown);
    GtkWidget *actions = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_widget_set_halign(actions, GTK_ALIGN_END);
    GtkWidget *cancel = gtk_button_new_with_label("Cancel");
    GtkWidget *move = gtk_button_new_with_label("Move");
    gtk_box_append(GTK_BOX(actions), cancel); gtk_box_append(GTK_BOX(actions), move);
    gtk_box_append(GTK_BOX(root), actions);
    g_object_set_data(G_OBJECT(window), "destination", dropdown);
    BookmarkEntryContext *context = g_new0(BookmarkEntryContext, 1);
    context->browser = saved->browser; context->window = window;
    context->row = row; context->list = list; context->folder = folder;
    context->old_url = g_strdup(url);
    g_object_set_data(G_OBJECT(cancel), "accept", GINT_TO_POINTER(FALSE));
    g_object_set_data(G_OBJECT(move), "accept", GINT_TO_POINTER(TRUE));
    g_signal_connect(cancel, "clicked", G_CALLBACK(bookmark_entry_move_finish), context);
    g_signal_connect(move, "clicked", G_CALLBACK(bookmark_entry_move_finish), context);
    gtk_window_present(GTK_WINDOW(window));
    g_ptr_array_unref(destinations); g_strfreev(names);
}

static void show_saved_items(Browser *browser, const char *group, const char *title);


static void bookmark_reorder_clicked(GtkButton *button, gpointer user_data) {
    (void)user_data;
    GtkWidget *row_box = gtk_widget_get_parent(GTK_WIDGET(button));
    GtkWidget *row = row_box ? gtk_widget_get_parent(row_box) : NULL;
    GtkWidget *list = row ? gtk_widget_get_parent(row) : NULL;
    SavedListContext *saved = list
        ? g_object_get_data(G_OBJECT(list), "saved-context") : NULL;
    const char *url = row ? g_object_get_data(G_OBJECT(row), "saved-uri") : NULL;
    if (!saved || !url) return;
    gint offset = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(button), "move-offset"));
    Browser *browser = saved->browser;
    char *group = g_strdup(saved->group);
    char *folder = bookmark_folder_from_group(browser, group);
    if (!folder) { g_free(group); return; }
    GError *error = NULL;
    if (bookmark_entry_reorder(browser->state, folder, url, offset, &error)) {
        save_session(browser);
        char *window_title = g_strdup_printf("Bookmarks — %s", folder);
        GtkRoot *root = gtk_widget_get_root(list);
        if (root && GTK_IS_WINDOW(root)) gtk_window_destroy(GTK_WINDOW(root));
        show_saved_items(browser, group, window_title);
        gtk_label_set_text(GTK_LABEL(browser->status),
                           "Bookmark order updated and saved");
        g_free(window_title);
    } else {
        gtk_label_set_text(GTK_LABEL(browser->status),
            error ? error->message : "Could not move bookmark");
    }
    g_clear_error(&error);
    g_free(folder);
    g_free(group);
}

static void bookmark_sort_changed(GObject *object, GParamSpec *pspec,
                                    gpointer user_data) {
    (void)pspec;
    GtkDropDown *dropdown = GTK_DROP_DOWN(object);
    GtkWidget *list = GTK_WIDGET(user_data);
    SavedListContext *saved = g_object_get_data(G_OBJECT(list), "saved-context");
    guint selected = gtk_drop_down_get_selected(dropdown);
    if (!saved || selected == GTK_INVALID_LIST_POSITION || selected == 0) return;
    Browser *browser = saved->browser;
    char *group = g_strdup(saved->group);
    char *folder = bookmark_folder_from_group(browser, group);
    if (!folder) { g_free(group); return; }
    GError *error = NULL;
    if (bookmark_folder_sort(browser->state, folder, selected - 1, &error)) {
        save_session(browser);
        char *window_title = g_strdup_printf("Bookmarks — %s", folder);
        GtkRoot *root = gtk_widget_get_root(list);
        if (root && GTK_IS_WINDOW(root)) gtk_window_destroy(GTK_WINDOW(root));
        show_saved_items(browser, group, window_title);
        g_free(window_title);
        gtk_label_set_text(GTK_LABEL(browser->status),
                           "Bookmark order updated and saved");
    } else {
        gtk_label_set_text(GTK_LABEL(browser->status),
            error ? error->message : "Could not sort bookmarks");
    }
    g_clear_error(&error);
    g_free(folder);
    g_free(group);
}

static void show_saved_items(Browser *browser, const char *group,
                             const char *title) {
    GtkWidget *dialog = gtk_window_new();
    gtk_window_set_title(GTK_WINDOW(dialog), title);
    gtk_window_set_default_size(GTK_WINDOW(dialog), 620, 520);
    gtk_window_set_transient_for(GTK_WINDOW(dialog), GTK_WINDOW(browser->window));
    gtk_window_set_destroy_with_parent(GTK_WINDOW(dialog), TRUE);
    gtk_window_set_modal(GTK_WINDOW(dialog), FALSE);

    GtkWidget *root = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_widget_set_margin_start(root, 12);
    gtk_widget_set_margin_end(root, 12);
    gtk_widget_set_margin_top(root, 12);
    gtk_widget_set_margin_bottom(root, 12);
    gtk_window_set_child(GTK_WINDOW(dialog), root);

    GtkWidget *toolbar = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    GtkWidget *search = gtk_search_entry_new();
    gtk_widget_set_hexpand(search, TRUE);
    gtk_search_entry_set_placeholder_text(GTK_SEARCH_ENTRY(search),
                                           "Search saved addresses");
    GtkWidget *clear = gtk_button_new_with_label("Clear all");
    gtk_box_append(GTK_BOX(toolbar), search);
    GtkWidget *sort_dropdown = NULL;
    if (g_str_has_prefix(group, "bookmark-folder-")) {
        const char *sort_options[] = {"Manual order", "Title A–Z", "Title Z–A",
                                      "URL A–Z", "URL Z–A", NULL};
        GtkStringList *sort_model = gtk_string_list_new(sort_options);
        GtkWidget *sort = gtk_drop_down_new(G_LIST_MODEL(sort_model), NULL);
        sort_dropdown = sort;
        char *folder_name = bookmark_folder_from_group(browser, group);
        if (folder_name) {
            char *folder_group = bookmark_group_name(folder_name);
            gint saved_sort = g_key_file_get_integer(browser->state, folder_group,
                                                       "sort-mode", NULL);
            if (saved_sort >= 1 && saved_sort <= 4)
                gtk_drop_down_set_selected(GTK_DROP_DOWN(sort), (guint)saved_sort);
            g_free(folder_group);
            g_free(folder_name);
        }
        gtk_widget_set_tooltip_text(sort, "Sort and save this bookmark folder");
        gtk_box_append(GTK_BOX(toolbar), sort);
    }
    gtk_box_append(GTK_BOX(toolbar), clear);
    gtk_box_append(GTK_BOX(root), toolbar);

    GtkWidget *scroll = gtk_scrolled_window_new();
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroll),
        GTK_POLICY_AUTOMATIC, GTK_POLICY_AUTOMATIC);
    gtk_widget_set_vexpand(scroll, TRUE);
    GtkWidget *list = gtk_list_box_new();
    gtk_list_box_set_selection_mode(GTK_LIST_BOX(list), GTK_SELECTION_NONE);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll), list);
    gtk_box_append(GTK_BOX(root), scroll);

    SavedListContext *context = g_new0(SavedListContext, 1);
    context->browser = browser;
    context->group = g_strdup(group);
    g_object_set_data_full(G_OBJECT(list), "saved-context",
                           context, saved_context_free);
    g_object_set_data(G_OBJECT(list), "saved-search", search);
    if (sort_dropdown)
        g_signal_connect(sort_dropdown, "notify::selected",
                         G_CALLBACK(bookmark_sort_changed), list);
    gtk_list_box_set_filter_func(GTK_LIST_BOX(list), saved_row_filter,
                                 context, NULL);
    g_signal_connect(search, "search-changed",
                     G_CALLBACK(saved_search_changed), list);
    g_signal_connect(clear, "clicked",
                     G_CALLBACK(clear_saved_items), list);

    gsize count = 0;
    char **items = g_key_file_get_string_list(browser->state, group, "items",
                                               &count, NULL);
    gsize title_count = 0;
    char **titles = g_key_file_get_string_list(browser->state, group, "titles", &title_count, NULL);
    for (gsize i = 0; items && i < count; i++) {
        GtkWidget *row = gtk_list_box_row_new();
        GtkWidget *row_box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
        const char *display_title = i < title_count && titles[i] && *titles[i]
            ? titles[i] : items[i];
        GtkWidget *label = gtk_label_new(display_title);
        gtk_label_set_xalign(GTK_LABEL(label), 0.0f);
        gtk_label_set_ellipsize(GTK_LABEL(label), PANGO_ELLIPSIZE_MIDDLE);
        gtk_widget_set_hexpand(label, TRUE);
        gtk_widget_set_margin_start(label, 8);
        gtk_widget_set_margin_top(label, 8);
        gtk_widget_set_margin_bottom(label, 8);
        GtkWidget *remove = gtk_button_new_with_label("Remove");
        gtk_widget_set_valign(remove, GTK_ALIGN_CENTER);
        gtk_box_append(GTK_BOX(row_box), label);
        if (g_str_has_prefix(group, "bookmark-folder-")) {
            GtkWidget *up = gtk_button_new_with_label("↑");
            GtkWidget *down = gtk_button_new_with_label("↓");
            gtk_widget_set_tooltip_text(up, "Move bookmark up");
            gtk_widget_set_tooltip_text(down, "Move bookmark down");
            gtk_widget_set_sensitive(up, i > 0);
            gtk_widget_set_sensitive(down, i + 1 < count);
            g_object_set_data(G_OBJECT(up), "move-offset", GINT_TO_POINTER(-1));
            g_object_set_data(G_OBJECT(down), "move-offset", GINT_TO_POINTER(1));
            gtk_box_append(GTK_BOX(row_box), up);
            gtk_box_append(GTK_BOX(row_box), down);
            g_signal_connect(up, "clicked", G_CALLBACK(bookmark_reorder_clicked), NULL);
            g_signal_connect(down, "clicked", G_CALLBACK(bookmark_reorder_clicked), NULL);
            GtkWidget *edit = gtk_button_new_with_label("Edit");
            GtkWidget *move = gtk_button_new_with_label("Move");
            gtk_widget_set_valign(edit, GTK_ALIGN_CENTER);
            gtk_widget_set_valign(move, GTK_ALIGN_CENTER);
            gtk_box_append(GTK_BOX(row_box), edit);
            gtk_box_append(GTK_BOX(row_box), move);
            g_signal_connect(edit, "clicked", G_CALLBACK(bookmark_entry_edit_clicked), NULL);
            g_signal_connect(move, "clicked", G_CALLBACK(bookmark_entry_move_clicked), NULL);
        }
        gtk_box_append(GTK_BOX(row_box), remove);
        gtk_list_box_row_set_child(GTK_LIST_BOX_ROW(row), row_box);
        g_object_set_data_full(G_OBJECT(row), "saved-uri",
                               g_strdup(items[i]), g_free);
        gtk_list_box_append(GTK_LIST_BOX(list), row);
        g_signal_connect(remove, "clicked",
                         G_CALLBACK(saved_remove_clicked), row);
    }
    g_strfreev(items);
    g_strfreev(titles);
    g_signal_connect(list, "row-activated",
                     G_CALLBACK(saved_row_activated), browser);
    gtk_window_present(GTK_WINDOW(dialog));
}

static char **bookmark_folders_load(Browser *browser, gsize *count) {
    char **folders = g_key_file_get_string_list(browser->state,
        "bookmark-folders", "names", count, NULL);
    if (!folders || !folders[0]) {
        g_strfreev(folders);
        const char *defaults[] = {"Bookmarks", NULL};
        g_key_file_set_string_list(browser->state, "bookmark-folders", "names",
                                   defaults, 1);
        folders = g_strdupv((char **)defaults);
        if (count) *count = 1;
        gsize legacy_count = 0;
        char **legacy = g_key_file_get_string_list(browser->state, "bookmarks",
            "items", &legacy_count, NULL);
        if (legacy && legacy_count) {
            char *key = g_compute_checksum_for_string(G_CHECKSUM_SHA256,
                                                        "Bookmarks", -1);
            char *group = g_strdup_printf("bookmark-folder-%s", key);
            g_key_file_set_string_list(browser->state, group, "items",
                                       (const gchar * const *)legacy, legacy_count);
            g_free(group);
            g_free(key);
        }
        g_strfreev(legacy);
    }
    return folders;
}

typedef struct {
    Browser *browser;
    GtkWidget *window;
    char *uri;
    GtkDropDown *folder;
} BookmarkDialogContext;

static void bookmark_dialog_finish(GtkButton *button, gpointer user_data) {
    BookmarkDialogContext *context = user_data;
    gboolean accept = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(button), "accept"));
    if (accept) {
        GObject *selected = gtk_drop_down_get_selected_item(context->folder);
        const char *folder_name = selected
            ? gtk_string_object_get_string(GTK_STRING_OBJECT(selected)) : NULL;
        if (folder_name && *folder_name) {
            char *group = bookmark_group_name(folder_name);
            gsize count = 0;
            char **old = g_key_file_get_string_list(context->browser->state,
                group, "items", &count, NULL);
            gboolean exists = FALSE;
            for (gsize i = 0; old && i < count; i++)
                if (g_strcmp0(old[i], context->uri) == 0) exists = TRUE;
            if (!exists) {
                GPtrArray *items = g_ptr_array_new_with_free_func(g_free);
                g_ptr_array_add(items, g_strdup(context->uri));
                for (gsize i = 0; old && i < count; i++)
                    g_ptr_array_add(items, g_strdup(old[i]));
                g_key_file_set_string_list(context->browser->state, group,
                    "items", (const gchar * const *)items->pdata, items->len);
                gsize title_count = 0;
                char **old_titles = g_key_file_get_string_list(context->browser->state,
                    group, "titles", &title_count, NULL);
                GPtrArray *titles = g_ptr_array_new_with_free_func(g_free);
                const char *page_title = webkit_web_view_get_title(current_view(context->browser));
                g_ptr_array_add(titles, g_strdup(page_title && *page_title ? page_title : context->uri));
                for (gsize i = 0; old && i < count; i++)
                    g_ptr_array_add(titles, g_strdup(i < title_count && old_titles[i]
                        ? old_titles[i] : old[i]));
                g_key_file_set_string_list(context->browser->state, group, "titles",
                    (const gchar * const *)titles->pdata, titles->len);
                g_ptr_array_unref(titles);
                g_strfreev(old_titles);
                g_ptr_array_unref(items);
                save_session(context->browser);
                gtk_label_set_text(GTK_LABEL(context->browser->status),
                                   "Bookmark saved");
            } else {
                gtk_label_set_text(GTK_LABEL(context->browser->status),
                                   "Already bookmarked in that folder");
            }
            g_strfreev(old);
            g_free(group);
        }
    }
    gtk_window_destroy(GTK_WINDOW(context->window));
    g_free(context->uri);
    g_free(context);
}

static void add_bookmark(GtkButton *button, Browser *browser) {
    (void)button;
    WebKitWebView *view = current_view(browser);
    const char *uri = view ? webkit_web_view_get_uri(view) : NULL;
    if (!uri || !*uri || g_str_has_prefix(uri, "about:")) return;

    GtkWidget *dialog = gtk_window_new();
    gtk_window_set_title(GTK_WINDOW(dialog), "Save bookmark");
    gtk_window_set_default_size(GTK_WINDOW(dialog), 360, 150);
    gtk_window_set_transient_for(GTK_WINDOW(dialog), GTK_WINDOW(browser->window));
    gtk_window_set_destroy_with_parent(GTK_WINDOW(dialog), TRUE);
    gtk_window_set_modal(GTK_WINDOW(dialog), TRUE);
    GtkWidget *content = gtk_box_new(GTK_ORIENTATION_VERTICAL, 10);
    gtk_widget_set_margin_start(content, 16);
    gtk_widget_set_margin_end(content, 16);
    gtk_widget_set_margin_top(content, 16);
    gtk_widget_set_margin_bottom(content, 16);
    gtk_window_set_child(GTK_WINDOW(dialog), content);
    gtk_box_append(GTK_BOX(content), gtk_label_new("Save this page in:"));

    gsize count = 0;
    char **folders = bookmark_folders_load(browser, &count);
    GtkStringList *model = gtk_string_list_new((const char * const *)folders);
    GtkWidget *dropdown = gtk_drop_down_new(G_LIST_MODEL(model), NULL);
    gtk_drop_down_set_selected(GTK_DROP_DOWN(dropdown), 0);
    gtk_box_append(GTK_BOX(content), dropdown);
    g_strfreev(folders);

    GtkWidget *actions = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_widget_set_halign(actions, GTK_ALIGN_END);
    GtkWidget *cancel = gtk_button_new_with_label("Cancel");
    GtkWidget *save = gtk_button_new_with_label("Save");
    gtk_box_append(GTK_BOX(actions), cancel);
    gtk_box_append(GTK_BOX(actions), save);
    gtk_box_append(GTK_BOX(content), actions);

    BookmarkDialogContext *context = g_new0(BookmarkDialogContext, 1);
    context->browser = browser;
    context->window = dialog;
    context->uri = g_strdup(uri);
    context->folder = GTK_DROP_DOWN(dropdown);
    g_object_set_data(G_OBJECT(cancel), "accept", GINT_TO_POINTER(FALSE));
    g_object_set_data(G_OBJECT(save), "accept", GINT_TO_POINTER(TRUE));
    g_signal_connect(cancel, "clicked", G_CALLBACK(bookmark_dialog_finish), context);
    g_signal_connect(save, "clicked", G_CALLBACK(bookmark_dialog_finish), context);
    gtk_window_present(GTK_WINDOW(dialog));
}

typedef struct {
    Browser *browser;
    GtkWidget *window;
    GtkWidget *entry;
} BookmarkFolderDialogContext;

static void bookmark_folder_dialog_finish(GtkButton *button, gpointer user_data) {
    BookmarkFolderDialogContext *context = user_data;
    gboolean accept = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(button), "accept"));
    if (accept) {
        const char *name = gtk_editable_get_text(GTK_EDITABLE(context->entry));
        char *clean = g_strdup(name ? name : "");
        g_strstrip(clean);
        if (*clean) {
            gsize count = 0;
            char **folders = bookmark_folders_load(context->browser, &count);
            gboolean exists = FALSE;
            for (gsize i = 0; folders && i < count; i++)
                if (g_ascii_strcasecmp(folders[i], clean) == 0) exists = TRUE;
            if (!exists) {
                GPtrArray *items = g_ptr_array_new_with_free_func(g_free);
                for (gsize i = 0; folders && i < count; i++)
                    g_ptr_array_add(items, g_strdup(folders[i]));
                g_ptr_array_add(items, g_strdup(clean));
                g_key_file_set_string_list(context->browser->state,
                    "bookmark-folders", "names",
                    (const gchar * const *)items->pdata, items->len);
                save_session(context->browser);
                gtk_label_set_text(GTK_LABEL(context->browser->status),
                                   "Bookmark folder created");
                g_ptr_array_unref(items);
            } else {
                gtk_label_set_text(GTK_LABEL(context->browser->status),
                                   "That bookmark folder already exists");
            }
            g_strfreev(folders);
        }
        g_free(clean);
    }
    gtk_window_destroy(GTK_WINDOW(context->window));
    g_free(context);
}

static void create_bookmark_folder(GtkButton *button, Browser *browser) {
    (void)button;
    GtkWidget *dialog = gtk_window_new();
    gtk_window_set_title(GTK_WINDOW(dialog), "New bookmark folder");
    gtk_window_set_default_size(GTK_WINDOW(dialog), 360, 130);
    gtk_window_set_transient_for(GTK_WINDOW(dialog), GTK_WINDOW(browser->window));
    gtk_window_set_destroy_with_parent(GTK_WINDOW(dialog), TRUE);
    gtk_window_set_modal(GTK_WINDOW(dialog), TRUE);
    GtkWidget *content = gtk_box_new(GTK_ORIENTATION_VERTICAL, 10);
    gtk_widget_set_margin_start(content, 16);
    gtk_widget_set_margin_end(content, 16);
    gtk_widget_set_margin_top(content, 16);
    gtk_widget_set_margin_bottom(content, 16);
    gtk_window_set_child(GTK_WINDOW(dialog), content);
    GtkWidget *entry = gtk_entry_new();
    gtk_entry_set_placeholder_text(GTK_ENTRY(entry), "Folder name");
    gtk_box_append(GTK_BOX(content), entry);
    GtkWidget *actions = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_widget_set_halign(actions, GTK_ALIGN_END);
    GtkWidget *cancel = gtk_button_new_with_label("Cancel");
    GtkWidget *create = gtk_button_new_with_label("Create");
    gtk_box_append(GTK_BOX(actions), cancel);
    gtk_box_append(GTK_BOX(actions), create);
    gtk_box_append(GTK_BOX(content), actions);

    BookmarkFolderDialogContext *context = g_new0(BookmarkFolderDialogContext, 1);
    context->browser = browser;
    context->window = dialog;
    context->entry = entry;
    g_object_set_data(G_OBJECT(cancel), "accept", GINT_TO_POINTER(FALSE));
    g_object_set_data(G_OBJECT(create), "accept", GINT_TO_POINTER(TRUE));
    g_signal_connect(cancel, "clicked",
        G_CALLBACK(bookmark_folder_dialog_finish), context);
    g_signal_connect(create, "clicked",
        G_CALLBACK(bookmark_folder_dialog_finish), context);
    gtk_window_present(GTK_WINDOW(dialog));
}

static void bookmark_folder_open(GtkButton *button, gpointer user_data) {
    Browser *browser = g_object_get_data(G_OBJECT(button), "browser");
    const char *name = g_object_get_data(G_OBJECT(button), "folder-name");
    if (!browser || !name) return;
    char *group = bookmark_group_name(name);
    char *title = g_strdup_printf("Bookmarks — %s", name);
    show_saved_items(browser, group, title);
    g_free(title);
    g_free(group);
    (void)user_data;
}


static GPtrArray *bookmark_folders_snapshot(Browser *browser) {
    gsize count = 0;
    char **names = bookmark_folders_load(browser, &count);
    GPtrArray *folders = g_ptr_array_new_with_free_func(bookmark_folder_free);
    for (gsize i = 0; names && i < count; i++) {
        BookmarkFolder *folder = bookmark_folder_new(names[i]);
        char *group = bookmark_group_name(names[i]);
        gsize url_count = 0, title_count = 0;
        char **urls = g_key_file_get_string_list(browser->state, group,
                                                   "items", &url_count, NULL);
        char **titles = g_key_file_get_string_list(browser->state, group,
                                                    "titles", &title_count, NULL);
        for (gsize j = 0; urls && j < url_count; j++) {
            g_ptr_array_add(folder->urls, g_strdup(urls[j]));
            g_ptr_array_add(folder->titles, g_strdup(j < title_count && titles[j]
                ? titles[j] : urls[j]));
        }
        g_strfreev(urls);
        g_strfreev(titles);
        g_free(group);
        g_ptr_array_add(folders, folder);
    }
    g_strfreev(names);
    return folders;
}

static void bookmark_export_saved(GObject *source, GAsyncResult *result,
                                  gpointer user_data) {
    Browser *browser = user_data;
    GError *error = NULL;
    GFile *file = gtk_file_dialog_save_finish(GTK_FILE_DIALOG(source), result, &error);
    if (browser->closing) {
        g_clear_object(&file);
        g_clear_error(&error);
        g_object_unref(source);
        return;
    }
    if (!file) {
        if (error && !g_error_matches(error, G_IO_ERROR, G_IO_ERROR_CANCELLED))
            gtk_label_set_text(GTK_LABEL(browser->status), error->message);
        g_clear_error(&error);
        g_object_unref(source);
        return;
    }
    GPtrArray *folders = bookmark_folders_snapshot(browser);
    char *html = bookmark_html_export(folders);
    char *path = g_file_get_path(file);
    if (path && g_file_set_contents(path, html, -1, &error)) {
        gtk_label_set_text(GTK_LABEL(browser->status), "Bookmarks exported");
    } else {
        gtk_label_set_text(GTK_LABEL(browser->status),
            error ? error->message : "Choose a local file to export bookmarks");
    }
    g_clear_error(&error);
    g_free(path);
    g_free(html);
    g_ptr_array_unref(folders);
    g_object_unref(file);
    g_object_unref(source);
}

static void bookmark_export_clicked(GtkButton *button, Browser *browser) {
    (void)button;
    GtkFileDialog *dialog = gtk_file_dialog_new();
    gtk_file_dialog_set_title(dialog, "Export bookmarks");
    gtk_file_dialog_set_initial_name(dialog, "bookmarks.html");
    gtk_file_dialog_save(dialog, GTK_WINDOW(browser->window), NULL,
                         bookmark_export_saved, browser);
}

static void bookmark_import_opened(GObject *source, GAsyncResult *result,
                                   gpointer user_data) {
    Browser *browser = user_data;
    GError *error = NULL;
    GFile *file = gtk_file_dialog_open_finish(GTK_FILE_DIALOG(source), result, &error);
    if (browser->closing) {
        g_clear_object(&file);
        g_clear_error(&error);
        g_object_unref(source);
        return;
    }
    if (!file) {
        if (error && !g_error_matches(error, G_IO_ERROR, G_IO_ERROR_CANCELLED))
            gtk_label_set_text(GTK_LABEL(browser->status), error->message);
        g_clear_error(&error);
        g_object_unref(source);
        return;
    }
    char *path = g_file_get_path(file);
    char *contents = NULL;
    if (!path || !g_file_get_contents(path, &contents, NULL, &error)) {
        gtk_label_set_text(GTK_LABEL(browser->status),
            error ? error->message : "Choose a local bookmark HTML file");
    } else {
        GPtrArray *imported = bookmark_html_import(contents, &error);
        if (!imported) {
            gtk_label_set_text(GTK_LABEL(browser->status),
                error ? error->message : "Could not read bookmark file");
        } else {
            gsize name_count = 0;
            char **old_names = bookmark_folders_load(browser, &name_count);
            GPtrArray *names = g_ptr_array_new_with_free_func(g_free);
            for (gsize i = 0; old_names && i < name_count; i++)
                g_ptr_array_add(names, g_strdup(old_names[i]));
            guint added = 0;
            for (guint i = 0; i < imported->len; i++) {
                BookmarkFolder *incoming = g_ptr_array_index(imported, i);
                char *group = bookmark_group_name(incoming->name);
                gboolean folder_exists = FALSE;
                for (guint j = 0; j < names->len; j++)
                    if (g_strcmp0(g_ptr_array_index(names, j), incoming->name) == 0)
                        folder_exists = TRUE;
                if (!folder_exists)
                    g_ptr_array_add(names, g_strdup(incoming->name));
                gsize existing_count = 0, existing_title_count = 0;
                char **existing = g_key_file_get_string_list(browser->state,
                    group, "items", &existing_count, NULL);
                char **existing_titles = g_key_file_get_string_list(browser->state,
                    group, "titles", &existing_title_count, NULL);
                GPtrArray *merged = g_ptr_array_new_with_free_func(g_free);
                GPtrArray *merged_titles = g_ptr_array_new_with_free_func(g_free);
                for (gsize j = 0; existing && j < existing_count; j++) {
                    g_ptr_array_add(merged, g_strdup(existing[j]));
                    g_ptr_array_add(merged_titles, g_strdup(j < existing_title_count && existing_titles[j]
                        ? existing_titles[j] : existing[j]));
                }
                for (guint j = 0; j < incoming->urls->len; j++) {
                    const char *url = g_ptr_array_index(incoming->urls, j);
                    gboolean duplicate = FALSE;
                    for (guint k = 0; k < merged->len; k++)
                        if (g_strcmp0(g_ptr_array_index(merged, k), url) == 0)
                            duplicate = TRUE;
                    if (!duplicate) {
                        g_ptr_array_add(merged, g_strdup(url));
                        const char *title = j < incoming->titles->len
                            ? g_ptr_array_index(incoming->titles, j) : url;
                        g_ptr_array_add(merged_titles, g_strdup(title));
                        added++;
                    }
                }
                if (merged->len) {
                    g_key_file_set_string_list(browser->state, group, "items",
                        (const gchar * const *)merged->pdata, merged->len);
                    g_key_file_set_string_list(browser->state, group, "titles",
                        (const gchar * const *)merged_titles->pdata, merged_titles->len);
                }
                g_ptr_array_unref(merged);
                g_ptr_array_unref(merged_titles);
                g_strfreev(existing);
                g_strfreev(existing_titles);
                g_free(group);
            }
            g_ptr_array_add(names, NULL);
            g_key_file_set_string_list(browser->state, "bookmark-folders", "names",
                (const gchar * const *)names->pdata, names->len - 1);
            save_session(browser);
            char *message = g_strdup_printf("Imported %u new bookmark%s",
                added, added == 1 ? "" : "s");
            gtk_label_set_text(GTK_LABEL(browser->status), message);
            g_free(message);
            g_ptr_array_unref(names);
            g_strfreev(old_names);
            g_ptr_array_unref(imported);
        }
    }
    g_clear_error(&error);
    g_free(contents);
    g_free(path);
    g_object_unref(file);
    g_object_unref(source);
}

static void bookmark_import_clicked(GtkButton *button, Browser *browser) {
    (void)button;
    GtkFileDialog *dialog = gtk_file_dialog_new();
    gtk_file_dialog_set_title(dialog, "Import bookmarks (HTML)");
    gtk_file_dialog_open(dialog, GTK_WINDOW(browser->window), NULL,
                         bookmark_import_opened, browser);
}


typedef struct {
    Browser *browser;
    GtkWidget *dialog;
    GtkWidget *entry;
    GtkWidget *folder_button;
    GtkWidget *row;
    char *old_name;
} FolderManageContext;

static void folder_manage_context_free(FolderManageContext *context) {
    if (!context) return;
    g_free(context->old_name);
    g_free(context);
}

static void folder_rename_finish(GtkButton *button, gpointer user_data) {
    FolderManageContext *context = user_data;
    if (GPOINTER_TO_INT(g_object_get_data(G_OBJECT(button), "accept"))) {
        const char *raw = gtk_editable_get_text(GTK_EDITABLE(context->entry));
        GError *error = NULL;
        if (bookmark_folder_rename(context->browser->state, context->old_name,
                                   raw, &error)) {
            char *clean = g_strdup(raw);
            g_strstrip(clean);
            g_object_set_data_full(G_OBJECT(context->folder_button), "folder-name",
                                   g_strdup(clean), g_free);
            gtk_button_set_label(GTK_BUTTON(context->folder_button), clean);
            save_session(context->browser);
            gtk_label_set_text(GTK_LABEL(context->browser->status),
                               "Bookmark folder renamed");
            g_free(clean);
        } else {
            gtk_label_set_text(GTK_LABEL(context->browser->status),
                error ? error->message : "Could not rename bookmark folder");
        }
        g_clear_error(&error);
    }
    gtk_window_destroy(GTK_WINDOW(context->dialog));
    folder_manage_context_free(context);
}

static void folder_rename_clicked(GtkButton *button, gpointer user_data) {
    (void)user_data;
    GtkWidget *row = gtk_widget_get_parent(GTK_WIDGET(button));
    GtkWidget *folder_button = row ? gtk_widget_get_first_child(row) : NULL;
    Browser *browser = g_object_get_data(G_OBJECT(button), "browser");
    const char *name = g_object_get_data(G_OBJECT(button), "folder-name");
    if (!browser || !name || !folder_button) return;
    GtkWidget *dialog = gtk_window_new();
    gtk_window_set_title(GTK_WINDOW(dialog), "Rename bookmark folder");
    gtk_window_set_default_size(GTK_WINDOW(dialog), 360, 140);
    gtk_window_set_transient_for(GTK_WINDOW(dialog), GTK_WINDOW(browser->window));
    gtk_window_set_destroy_with_parent(GTK_WINDOW(dialog), TRUE);
    gtk_window_set_modal(GTK_WINDOW(dialog), TRUE);
    GtkWidget *content = gtk_box_new(GTK_ORIENTATION_VERTICAL, 10);
    gtk_widget_set_margin_start(content, 16);
    gtk_widget_set_margin_end(content, 16);
    gtk_widget_set_margin_top(content, 16);
    gtk_widget_set_margin_bottom(content, 16);
    gtk_window_set_child(GTK_WINDOW(dialog), content);
    GtkWidget *entry = gtk_entry_new();
    gtk_editable_set_text(GTK_EDITABLE(entry), name);
    gtk_box_append(GTK_BOX(content), entry);
    GtkWidget *actions = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_widget_set_halign(actions, GTK_ALIGN_END);
    GtkWidget *cancel = gtk_button_new_with_label("Cancel");
    GtkWidget *rename = gtk_button_new_with_label("Rename");
    gtk_box_append(GTK_BOX(actions), cancel);
    gtk_box_append(GTK_BOX(actions), rename);
    gtk_box_append(GTK_BOX(content), actions);
    FolderManageContext *context = g_new0(FolderManageContext, 1);
    context->browser = browser; context->dialog = dialog; context->entry = entry;
    context->folder_button = folder_button; context->row = row;
    context->old_name = g_strdup(name);
    g_object_set_data(G_OBJECT(cancel), "accept", GINT_TO_POINTER(FALSE));
    g_object_set_data(G_OBJECT(rename), "accept", GINT_TO_POINTER(TRUE));
    g_signal_connect(cancel, "clicked", G_CALLBACK(folder_rename_finish), context);
    g_signal_connect(rename, "clicked", G_CALLBACK(folder_rename_finish), context);
    gtk_window_present(GTK_WINDOW(dialog));
}

static void folder_delete_finish(GtkButton *button, gpointer user_data) {
    FolderManageContext *context = user_data;
    if (GPOINTER_TO_INT(g_object_get_data(G_OBJECT(button), "accept"))) {
        GError *error = NULL;
        if (bookmark_folder_delete(context->browser->state, context->old_name, &error)) {
            save_session(context->browser);
            GtkWidget *list_row = gtk_widget_get_parent(context->row);
            GtkWidget *list = list_row ? gtk_widget_get_parent(list_row) : NULL;
            if (list && GTK_IS_LIST_BOX(list))
                gtk_list_box_remove(GTK_LIST_BOX(list), list_row);
            gtk_label_set_text(GTK_LABEL(context->browser->status),
                "Folder deleted; its bookmarks were moved to Bookmarks");
        } else {
            gtk_label_set_text(GTK_LABEL(context->browser->status),
                error ? error->message : "Could not delete bookmark folder");
        }
        g_clear_error(&error);
    }
    gtk_window_destroy(GTK_WINDOW(context->dialog));
    folder_manage_context_free(context);
}

static void folder_delete_clicked(GtkButton *button, gpointer user_data) {
    (void)user_data;
    GtkWidget *row = gtk_widget_get_parent(GTK_WIDGET(button));
    Browser *browser = g_object_get_data(G_OBJECT(button), "browser");
    const char *name = g_object_get_data(G_OBJECT(button), "folder-name");
    if (!browser || !name || !row) return;
    if (g_ascii_strcasecmp(name, "Bookmarks") == 0) {
        gtk_label_set_text(GTK_LABEL(browser->status),
                           "The default Bookmarks folder cannot be deleted");
        return;
    }
    GtkWidget *dialog = gtk_window_new();
    gtk_window_set_title(GTK_WINDOW(dialog), "Delete bookmark folder?");
    gtk_window_set_default_size(GTK_WINDOW(dialog), 380, 150);
    gtk_window_set_transient_for(GTK_WINDOW(dialog), GTK_WINDOW(browser->window));
    gtk_window_set_destroy_with_parent(GTK_WINDOW(dialog), TRUE);
    gtk_window_set_modal(GTK_WINDOW(dialog), TRUE);
    GtkWidget *content = gtk_box_new(GTK_ORIENTATION_VERTICAL, 10);
    gtk_widget_set_margin_start(content, 16);
    gtk_widget_set_margin_end(content, 16);
    gtk_widget_set_margin_top(content, 16);
    gtk_widget_set_margin_bottom(content, 16);
    gtk_window_set_child(GTK_WINDOW(dialog), content);
    char *message = g_strdup_printf("Delete “%s”? Its bookmarks will be moved to Bookmarks.", name);
    gtk_box_append(GTK_BOX(content), gtk_label_new(message));
    g_free(message);
    GtkWidget *actions = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_widget_set_halign(actions, GTK_ALIGN_END);
    GtkWidget *cancel = gtk_button_new_with_label("Cancel");
    GtkWidget *remove = gtk_button_new_with_label("Delete folder");
    gtk_box_append(GTK_BOX(actions), cancel);
    gtk_box_append(GTK_BOX(actions), remove);
    gtk_box_append(GTK_BOX(content), actions);
    FolderManageContext *context = g_new0(FolderManageContext, 1);
    context->browser = browser; context->dialog = dialog; context->row = row;
    context->old_name = g_strdup(name);
    g_object_set_data(G_OBJECT(cancel), "accept", GINT_TO_POINTER(FALSE));
    g_object_set_data(G_OBJECT(remove), "accept", GINT_TO_POINTER(TRUE));
    g_signal_connect(cancel, "clicked", G_CALLBACK(folder_delete_finish), context);
    g_signal_connect(remove, "clicked", G_CALLBACK(folder_delete_finish), context);
    gtk_window_present(GTK_WINDOW(dialog));
}

static void show_bookmarks(GtkButton *button, Browser *browser) {
    (void)button;
    GtkWidget *window = gtk_window_new();
    gtk_window_set_title(GTK_WINDOW(window), "Bookmark folders");
    gtk_window_set_default_size(GTK_WINDOW(window), 420, 460);
    gtk_window_set_transient_for(GTK_WINDOW(window), GTK_WINDOW(browser->window));
    gtk_window_set_destroy_with_parent(GTK_WINDOW(window), TRUE);
    GtkWidget *root = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_widget_set_margin_start(root, 12);
    gtk_widget_set_margin_end(root, 12);
    gtk_widget_set_margin_top(root, 12);
    gtk_widget_set_margin_bottom(root, 12);
    gtk_window_set_child(GTK_WINDOW(window), root);
    GtkWidget *transfer = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    GtkWidget *import = gtk_button_new_with_label("Import HTML…");
    GtkWidget *export = gtk_button_new_with_label("Export HTML…");
    gtk_box_append(GTK_BOX(transfer), import);
    gtk_box_append(GTK_BOX(transfer), export);
    gtk_box_append(GTK_BOX(root), transfer);
    g_signal_connect(import, "clicked", G_CALLBACK(bookmark_import_clicked), browser);
    g_signal_connect(export, "clicked", G_CALLBACK(bookmark_export_clicked), browser);
    GtkWidget *list = gtk_list_box_new();
    gtk_list_box_set_selection_mode(GTK_LIST_BOX(list), GTK_SELECTION_NONE);
    gtk_widget_set_vexpand(list, TRUE);
    gtk_box_append(GTK_BOX(root), list);
    gsize count = 0;
    char **folders = bookmark_folders_load(browser, &count);
    for (gsize i = 0; folders && i < count; i++) {
        GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
        GtkWidget *open = gtk_button_new_with_label(folders[i]);
        gtk_widget_set_hexpand(open, TRUE);
        gtk_widget_set_halign(open, GTK_ALIGN_FILL);
        g_object_set_data(G_OBJECT(open), "browser", browser);
        g_object_set_data_full(G_OBJECT(open), "folder-name",
                               g_strdup(folders[i]), g_free);
        g_signal_connect(open, "clicked", G_CALLBACK(bookmark_folder_open), NULL);
        gtk_box_append(GTK_BOX(row), open);
        GtkWidget *rename = gtk_button_new_with_label("Rename");
        GtkWidget *remove = gtk_button_new_with_label("Delete");
        g_object_set_data(G_OBJECT(rename), "browser", browser);
        g_object_set_data(G_OBJECT(remove), "browser", browser);
        g_object_set_data_full(G_OBJECT(rename), "folder-name", g_strdup(folders[i]), g_free);
        g_object_set_data_full(G_OBJECT(remove), "folder-name", g_strdup(folders[i]), g_free);
        g_signal_connect(rename, "clicked", G_CALLBACK(folder_rename_clicked), NULL);
        g_signal_connect(remove, "clicked", G_CALLBACK(folder_delete_clicked), NULL);
        gtk_box_append(GTK_BOX(row), rename);
        gtk_box_append(GTK_BOX(row), remove);
        gtk_list_box_append(GTK_LIST_BOX(list), row);
    }
    g_strfreev(folders);
    GtkWidget *create = gtk_button_new_with_label("Create folder");
    gtk_box_append(GTK_BOX(root), create);
    g_signal_connect(create, "clicked", G_CALLBACK(create_bookmark_folder), browser);
    gtk_window_present(GTK_WINDOW(window));
}

static void show_history(GtkButton *button, Browser *browser) {
    (void)button;
    show_saved_items(browser, "history", "History");
}

typedef struct {
    Browser *browser;
    GtkWidget *window;
    GtkWidget *entry;
    int tab_id;
} TabGroupDialogContext;

static void tab_group_dialog_finish(GtkButton *button, gpointer user_data) {
    TabGroupDialogContext *context = user_data;
    gboolean accept = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(button), "accept"));
    BrowserTab *tab = tab_by_id(context->browser, context->tab_id);
    if (accept && tab) {
        const char *raw = gtk_editable_get_text(GTK_EDITABLE(context->entry));
        char *name = g_strdup(raw ? raw : "");
        g_strstrip(name);
        if (*name) {
            gsize count = 0;
            char **old = g_key_file_get_string_list(context->browser->state,
                "tab-groups", "names", &count, NULL);
            gboolean exists = FALSE;
            for (gsize i = 0; old && i < count; i++)
                if (g_ascii_strcasecmp(old[i], name) == 0) exists = TRUE;
            if (!exists) {
                GPtrArray *names = g_ptr_array_new_with_free_func(g_free);
                for (gsize i = 0; old && i < count; i++)
                    g_ptr_array_add(names, g_strdup(old[i]));
                g_ptr_array_add(names, g_strdup(name));
                g_key_file_set_string_list(context->browser->state, "tab-groups",
                    "names", (const gchar * const *)names->pdata, names->len);
                g_ptr_array_unref(names);
            }
            g_strfreev(old);
        }
        g_free(tab->state->group);
        tab->state->group = *name ? g_strdup(name) : NULL;
        refresh_tab_label(tab);
        save_session(context->browser);
        gtk_label_set_text(GTK_LABEL(context->browser->status),
            *name ? "Tab group updated" : "Tab removed from group");
        g_free(name);
    }
    gtk_window_destroy(GTK_WINDOW(context->window));
}

static void show_tab_group_dialog(GtkButton *button, Browser *browser) {
    (void)button;
    WebKitWebView *view = current_view(browser);
    if (!view || view_is_private(view)) {
        gtk_label_set_text(GTK_LABEL(browser->status),
            "Private tabs cannot be saved in tab groups");
        return;
    }
    GtkWidget *window = gtk_window_new();
    gtk_window_set_title(GTK_WINDOW(window), "Tab group");
    gtk_window_set_default_size(GTK_WINDOW(window), 360, 140);
    gtk_window_set_transient_for(GTK_WINDOW(window), GTK_WINDOW(browser->window));
    gtk_window_set_destroy_with_parent(GTK_WINDOW(window), TRUE);
    gtk_window_set_modal(GTK_WINDOW(window), TRUE);
    GtkWidget *root = gtk_box_new(GTK_ORIENTATION_VERTICAL, 10);
    gtk_widget_set_margin_start(root, 16);
    gtk_widget_set_margin_end(root, 16);
    gtk_widget_set_margin_top(root, 16);
    gtk_widget_set_margin_bottom(root, 16);
    gtk_window_set_child(GTK_WINDOW(window), root);
    gtk_box_append(GTK_BOX(root), gtk_label_new(
        "Enter a group name. Leave it empty to ungroup this tab."));
    GtkWidget *entry = gtk_entry_new();
    gtk_entry_set_placeholder_text(GTK_ENTRY(entry), "e.g. Work, Research, Personal");
    const char *current = current_tab(browser)->state->group;
    if (current) gtk_editable_set_text(GTK_EDITABLE(entry), current);
    gtk_box_append(GTK_BOX(root), entry);
    GtkWidget *actions = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_widget_set_halign(actions, GTK_ALIGN_END);
    GtkWidget *cancel = gtk_button_new_with_label("Cancel");
    GtkWidget *apply = gtk_button_new_with_label("Apply");
    gtk_box_append(GTK_BOX(actions), cancel);
    gtk_box_append(GTK_BOX(actions), apply);
    gtk_box_append(GTK_BOX(root), actions);
    TabGroupDialogContext *context = g_new0(TabGroupDialogContext, 1);
    context->browser = browser;
    context->window = window;
    context->entry = entry;
    context->tab_id = current_tab(browser)->id;
    g_object_set_data_full(G_OBJECT(window), "tab-group-dialog", context, g_free);
    g_object_set_data(G_OBJECT(cancel), "accept", GINT_TO_POINTER(FALSE));
    g_object_set_data(G_OBJECT(apply), "accept", GINT_TO_POINTER(TRUE));
    g_signal_connect(cancel, "clicked", G_CALLBACK(tab_group_dialog_finish), context);
    g_signal_connect(apply, "clicked", G_CALLBACK(tab_group_dialog_finish), context);
    gtk_window_present(GTK_WINDOW(window));
}


static gboolean profile_name_is_valid(const char *name) {
    if (!name || !*name || strlen(name) > 32 || !g_ascii_isalpha(name[0]))
        return FALSE;
    for (const char *p = name; *p; p++)
        if (!g_ascii_isalnum(*p) && *p != '-') return FALSE;
    return TRUE;
}

typedef struct {
    Browser *browser;
    GtkWidget *window;
    GtkWidget *entry;
    GtkWidget *status;
} ProfileDialog;

static void profile_launch(ProfileDialog *context, const char *profile) {
    char *executable = g_file_read_link("/proc/self/exe", NULL);
    if (!executable) {
        gtk_label_set_text(GTK_LABEL(context->status),
            "Could not locate the Search Linux executable in PATH.");
        return;
    }
    char *argv[] = { executable, NULL };
    char **base_env = g_get_environ();
    char **env = g_environ_setenv(base_env,
        "SEARCH_LINUX_PROFILE", profile, TRUE);
    g_strfreev(base_env);
    GError *error = NULL;
    if (!g_spawn_async(NULL, argv, env, G_SPAWN_SEARCH_PATH,
                       NULL, NULL, NULL, &error)) {
        gtk_label_set_text(GTK_LABEL(context->status),
            error ? error->message : "Could not launch this profile.");
        g_clear_error(&error);
    } else {
        gtk_label_set_text(GTK_LABEL(context->status),
            "Profile launched in a separate browser instance.");
    }
    g_strfreev(env);
    g_free(executable);
}

static void profile_launch_clicked(GtkButton *button, gpointer user_data) {
    ProfileDialog *context = user_data;
    const char *profile = g_object_get_data(G_OBJECT(button), "profile-name");
    if (profile) profile_launch(context, profile);
}

static void profile_create_clicked(GtkButton *button, gpointer user_data) {
    (void)button;
    ProfileDialog *context = user_data;
    char *name = g_ascii_strdown(
        gtk_editable_get_text(GTK_EDITABLE(context->entry)), -1);
    if (!profile_name_is_valid(name)) {
        gtk_label_set_text(GTK_LABEL(context->status),
            "Use 1–32 letters, digits or hyphens; begin with a letter.");
        g_free(name);
        return;
    }
    if (g_str_equal(name, "default")) {
        gtk_label_set_text(GTK_LABEL(context->status),
            "The default profile already exists.");
        g_free(name);
        return;
    }
    char *path = g_build_filename(g_get_user_data_dir(), "search-linux",
                                  "profiles", name, NULL);
    if (g_file_test(path, G_FILE_TEST_EXISTS)) {
        gtk_label_set_text(GTK_LABEL(context->status),
            "That profile already exists. Select it from the list.");
    } else if (g_mkdir_with_parents(path, 0700) != 0) {
        gtk_label_set_text(GTK_LABEL(context->status),
            "Could not create the profile directory.");
    } else {
        profile_launch(context, name);
    }
    g_free(path);
    g_free(name);
}


typedef struct {
    ProfileDialog *manager;
    GtkWidget *window;
    GtkWidget *entry;
    GtkWidget *status;
    char *old_name;
} ProfileRenameDialog;

static void profile_rename_finish(GtkButton *button, gpointer user_data) {
    (void)button;
    ProfileRenameDialog *rename = user_data;
    char *new_name = g_ascii_strdown(
        gtk_editable_get_text(GTK_EDITABLE(rename->entry)), -1);
    if (!profile_name_is_valid(new_name) || g_str_equal(new_name, "default")) {
        gtk_label_set_text(GTK_LABEL(rename->status),
            "Use 1–32 letters, digits or hyphens; begin with a letter.");
        g_free(new_name);
        return;
    }
    if (g_str_equal(new_name, rename->old_name)) {
        gtk_label_set_text(GTK_LABEL(rename->status), "Choose a different name.");
        g_free(new_name);
        return;
    }
    char *data_root = g_build_filename(g_get_user_data_dir(),
        "search-linux", "profiles", NULL);
    char *cache_root = g_build_filename(g_get_user_cache_dir(),
        "search-linux", "profiles", NULL);
    char *old_data = g_build_filename(data_root, rename->old_name, NULL);
    char *new_data = g_build_filename(data_root, new_name, NULL);
    char *old_cache = g_build_filename(cache_root, rename->old_name, NULL);
    char *new_cache = g_build_filename(cache_root, new_name, NULL);
    if (g_file_test(new_data, G_FILE_TEST_EXISTS)) {
        gtk_label_set_text(GTK_LABEL(rename->status),
            "A profile with that name already exists.");
        goto rename_cleanup;
    }
    GFile *source_data = g_file_new_for_path(old_data);
    GFile *target_data = g_file_new_for_path(new_data);
    GError *error = NULL;
    if (!g_file_move(source_data, target_data, G_FILE_COPY_NONE,
                     NULL, NULL, NULL, &error)) {
        gtk_label_set_text(GTK_LABEL(rename->status),
            error ? error->message : "Could not rename the profile data.");
        g_clear_error(&error);
        g_object_unref(source_data);
        g_object_unref(target_data);
        goto rename_cleanup;
    }
    g_object_unref(source_data);
    g_object_unref(target_data);
    gboolean cache_moved = FALSE;
    if (g_file_test(old_cache, G_FILE_TEST_EXISTS)) {
        GFile *source_cache = g_file_new_for_path(old_cache);
        GFile *target_cache = g_file_new_for_path(new_cache);
        if (!g_file_move(source_cache, target_cache, G_FILE_COPY_NONE,
                         NULL, NULL, NULL, &error)) {
            GFile *rollback_source = g_file_new_for_path(new_data);
            GFile *rollback_target = g_file_new_for_path(old_data);
            GError *rollback_error = NULL;
            g_file_move(rollback_source, rollback_target, G_FILE_COPY_NONE,
                        NULL, NULL, NULL, &rollback_error);
            gtk_label_set_text(GTK_LABEL(rename->status),
                error ? error->message : "Could not rename the profile cache.");
            if (rollback_error) {
                g_warning("Profile rename rollback failed: %s",
                          rollback_error->message);
                g_clear_error(&rollback_error);
            }
            g_clear_error(&error);
            g_object_unref(rollback_source);
            g_object_unref(rollback_target);
            g_object_unref(source_cache);
            g_object_unref(target_cache);
            goto rename_cleanup;
        }
        g_object_unref(source_cache);
        g_object_unref(target_cache);
        cache_moved = TRUE;
    }

    if (!passwords_rename_profile(rename->old_name, new_name, &error)) {
        GFile *rollback_data_source = g_file_new_for_path(new_data);
        GFile *rollback_data_target = g_file_new_for_path(old_data);
        GError *rollback_error = NULL;
        if (!g_file_move(rollback_data_source, rollback_data_target,
                         G_FILE_COPY_NONE, NULL, NULL, NULL, &rollback_error)) {
            g_warning("Profile data rollback after credential migration failure: %s",
                      rollback_error ? rollback_error->message : "unknown error");
            g_clear_error(&rollback_error);
        }
        g_object_unref(rollback_data_source);
        g_object_unref(rollback_data_target);
        if (cache_moved && g_file_test(new_cache, G_FILE_TEST_EXISTS)) {
            GFile *rollback_cache_source = g_file_new_for_path(new_cache);
            GFile *rollback_cache_target = g_file_new_for_path(old_cache);
            rollback_error = NULL;
            if (!g_file_move(rollback_cache_source, rollback_cache_target,
                             G_FILE_COPY_NONE, NULL, NULL, NULL, &rollback_error)) {
                g_warning("Profile cache rollback after credential migration failure: %s",
                          rollback_error ? rollback_error->message : "unknown error");
                g_clear_error(&rollback_error);
            }
            g_object_unref(rollback_cache_source);
            g_object_unref(rollback_cache_target);
        }
        gtk_label_set_text(GTK_LABEL(rename->status),
            error ? error->message : "Could not migrate saved profile credentials.");
        g_clear_error(&error);
        goto rename_cleanup;
    }

    gtk_label_set_text(GTK_LABEL(rename->status),
        "Profile renamed. Browsing data and saved credentials moved. Opening the renamed profile…");
    profile_launch(rename->manager, new_name);

rename_cleanup:
    g_free(data_root); g_free(cache_root);
    g_free(old_data); g_free(new_data);
    g_free(old_cache); g_free(new_cache);
    g_free(new_name);
}

static void profile_rename_dialog_free(gpointer data) {
    ProfileRenameDialog *context = data;
    if (!context) return;
    g_free(context->old_name);
    g_free(context);
}

static void profile_rename_clicked(GtkButton *button, gpointer user_data) {
    ProfileDialog *manager = user_data;
    const char *old_name = g_object_get_data(G_OBJECT(button), "profile-name");
    if (!old_name || g_str_equal(old_name, manager->browser->profile_name))
        return;
    GtkWidget *window = gtk_window_new();
    gtk_window_set_title(GTK_WINDOW(window), "Rename browser profile");
    gtk_window_set_default_size(GTK_WINDOW(window), 360, 150);
    gtk_window_set_transient_for(GTK_WINDOW(window), GTK_WINDOW(manager->window));
    gtk_window_set_destroy_with_parent(GTK_WINDOW(window), TRUE);
    gtk_window_set_modal(GTK_WINDOW(window), TRUE);
    GtkWidget *root = gtk_box_new(GTK_ORIENTATION_VERTICAL, 10);
    gtk_widget_set_margin_start(root, 14); gtk_widget_set_margin_end(root, 14);
    gtk_widget_set_margin_top(root, 14); gtk_widget_set_margin_bottom(root, 14);
    gtk_window_set_child(GTK_WINDOW(window), root);
    GtkWidget *entry = gtk_entry_new();
    gtk_editable_set_text(GTK_EDITABLE(entry), old_name);
    gtk_box_append(GTK_BOX(root), entry);
    GtkWidget *status = gtk_label_new(
        "Close this profile in other windows before renaming it.");
    gtk_label_set_wrap(GTK_LABEL(status), TRUE);
    gtk_box_append(GTK_BOX(root), status);
    GtkWidget *rename_button = gtk_button_new_with_label("Rename");
    gtk_widget_set_halign(rename_button, GTK_ALIGN_END);
    gtk_box_append(GTK_BOX(root), rename_button);
    ProfileRenameDialog *context = g_new0(ProfileRenameDialog, 1);
    context->manager = manager;
    context->window = window;
    context->entry = entry;
    context->status = status;
    context->old_name = g_strdup(old_name);
    g_signal_connect(rename_button, "clicked",
                     G_CALLBACK(profile_rename_finish), context);
    g_object_set_data_full(G_OBJECT(window), "rename-context", context,
        profile_rename_dialog_free);
    gtk_window_present(GTK_WINDOW(window));
}


typedef struct {
    ProfileDialog *manager;
    GtkWidget *window;
    GtkWidget *entry;
    GtkWidget *status;
    char *profile_name;
} ProfileDeleteDialog;

static gboolean profile_move_to_trash(const char *path, GError **error) {
    if (!g_file_test(path, G_FILE_TEST_EXISTS)) return TRUE;
    GFile *file = g_file_new_for_path(path);
    gboolean ok = g_file_trash(file, NULL, error);
    g_object_unref(file);
    return ok;
}

static void profile_delete_confirm(GtkButton *button, gpointer user_data) {
    (void)button;
    ProfileDeleteDialog *context = user_data;
    const char *typed = gtk_editable_get_text(GTK_EDITABLE(context->entry));
    if (g_strcmp0(typed, context->profile_name) != 0) {
        gtk_label_set_text(GTK_LABEL(context->status),
            "The name does not match. Nothing has been deleted.");
        return;
    }
    if (g_str_equal(context->profile_name, "default") ||
        g_str_equal(context->profile_name,
                    context->manager->browser->profile_name)) {
        gtk_label_set_text(GTK_LABEL(context->status),
            "The default and currently active profiles are protected.");
        return;
    }
    char *data_path = g_build_filename(g_get_user_data_dir(),
        "search-linux", "profiles", context->profile_name, NULL);
    char *cache_path = g_build_filename(g_get_user_cache_dir(),
        "search-linux", "profiles", context->profile_name, NULL);
    if (!g_file_test(data_path, G_FILE_TEST_IS_DIR)) {
        gtk_label_set_text(GTK_LABEL(context->status),
            "Profile data directory was not found; nothing was removed.");
        g_free(data_path);
        g_free(cache_path);
        return;
    }
    GError *error = NULL;
    if (!profile_move_to_trash(cache_path, &error)) {
        gtk_label_set_text(GTK_LABEL(context->status),
            error ? error->message : "Could not move profile cache to Trash.");
        g_clear_error(&error);
        g_free(data_path);
        g_free(cache_path);
        return;
    }
    if (!profile_move_to_trash(data_path, &error)) {
        gtk_label_set_text(GTK_LABEL(context->status),
            error ? error->message :
            "The cache was moved to Trash, but profile data could not be moved.");
        g_clear_error(&error);
        g_free(data_path);
        g_free(cache_path);
        return;
    }
    if (!passwords_delete_profile(context->profile_name, &error)) {
        gtk_label_set_text(GTK_LABEL(context->status),
            error ? error->message :
            "Profile data was moved to Trash, but keyring cleanup failed.");
        g_clear_error(&error);
        g_free(data_path);
        g_free(cache_path);
        return;
    }
    gtk_label_set_text(GTK_LABEL(context->status),
        "Profile data and cache moved to desktop Trash; profile credentials cleared.");
    g_free(data_path);
    g_free(cache_path);
    gtk_widget_set_sensitive(context->entry, FALSE);
}

static void profile_delete_dialog_free(gpointer data) {
    ProfileDeleteDialog *context = data;
    if (!context) return;
    g_free(context->profile_name);
    g_free(context);
}

static void profile_delete_clicked(GtkButton *button, gpointer user_data) {
    ProfileDialog *manager = user_data;
    const char *profile = g_object_get_data(G_OBJECT(button), "profile-name");
    if (!profile || g_str_equal(profile, "default") ||
        g_str_equal(profile, manager->browser->profile_name))
        return;
    GtkWidget *window = gtk_window_new();
    gtk_window_set_title(GTK_WINDOW(window), "Delete browser profile");
    gtk_window_set_default_size(GTK_WINDOW(window), 390, 210);
    gtk_window_set_transient_for(GTK_WINDOW(window), GTK_WINDOW(manager->window));
    gtk_window_set_destroy_with_parent(GTK_WINDOW(window), TRUE);
    gtk_window_set_modal(GTK_WINDOW(window), TRUE);
    GtkWidget *root = gtk_box_new(GTK_ORIENTATION_VERTICAL, 10);
    gtk_widget_set_margin_start(root, 14); gtk_widget_set_margin_end(root, 14);
    gtk_widget_set_margin_top(root, 14); gtk_widget_set_margin_bottom(root, 14);
    gtk_window_set_child(GTK_WINDOW(window), root);
    char *warning = g_strdup_printf(
        "Move profile ‘%s’ and its cache to desktop Trash? Type the exact profile name to confirm. Close all windows using it first.",
        profile);
    GtkWidget *label = gtk_label_new(warning);
    g_free(warning);
    gtk_label_set_wrap(GTK_LABEL(label), TRUE);
    gtk_box_append(GTK_BOX(root), label);
    GtkWidget *entry = gtk_entry_new();
    gtk_entry_set_placeholder_text(GTK_ENTRY(entry), "Type profile name");
    gtk_box_append(GTK_BOX(root), entry);
    GtkWidget *status = gtk_label_new(
        "The profile's saved keyring credentials will also be cleared.");
    gtk_label_set_wrap(GTK_LABEL(status), TRUE);
    gtk_box_append(GTK_BOX(root), status);
    GtkWidget *remove = gtk_button_new_with_label("Move to Trash");
    gtk_widget_set_halign(remove, GTK_ALIGN_END);
    gtk_box_append(GTK_BOX(root), remove);
    ProfileDeleteDialog *context = g_new0(ProfileDeleteDialog, 1);
    context->manager = manager;
    context->window = window;
    context->entry = entry;
    context->status = status;
    context->profile_name = g_strdup(profile);
    g_signal_connect(remove, "clicked",
        G_CALLBACK(profile_delete_confirm), context);
    g_object_set_data_full(G_OBJECT(window), "delete-context", context,
        profile_delete_dialog_free);
    gtk_window_present(GTK_WINDOW(window));
}

static void show_profile_manager(GtkButton *button, Browser *browser) {
    (void)button;
    GtkWidget *window = gtk_window_new();
    gtk_window_set_title(GTK_WINDOW(window), "Browser profiles");
    gtk_window_set_default_size(GTK_WINDOW(window), 460, 360);
    gtk_window_set_transient_for(GTK_WINDOW(window), GTK_WINDOW(browser->window));
    gtk_window_set_destroy_with_parent(GTK_WINDOW(window), TRUE);
    gtk_window_set_modal(GTK_WINDOW(window), TRUE);
    GtkWidget *root = gtk_box_new(GTK_ORIENTATION_VERTICAL, 10);
    gtk_widget_set_margin_start(root, 16);
    gtk_widget_set_margin_end(root, 16);
    gtk_widget_set_margin_top(root, 16);
    gtk_widget_set_margin_bottom(root, 16);
    gtk_window_set_child(GTK_WINDOW(window), root);

    char *current = g_strdup_printf("Current profile: %s",
        browser->profile_name ? browser->profile_name : "default");
    GtkWidget *current_label = gtk_label_new(current);
    gtk_label_set_xalign(GTK_LABEL(current_label), 0.0f);
    gtk_box_append(GTK_BOX(root), current_label);
    g_free(current);
    GtkWidget *hint = gtk_label_new(
        "Profiles run in separate browser instances with isolated browsing data.");
    gtk_label_set_wrap(GTK_LABEL(hint), TRUE);
    gtk_label_set_xalign(GTK_LABEL(hint), 0.0f);
    gtk_box_append(GTK_BOX(root), hint);

    ProfileDialog *context = g_new0(ProfileDialog, 1);
    context->browser = browser;
    context->window = window;
    GtkWidget *list = gtk_list_box_new();
    gtk_list_box_set_selection_mode(GTK_LIST_BOX(list), GTK_SELECTION_NONE);
    gtk_widget_set_vexpand(list, TRUE);
    gtk_box_append(GTK_BOX(root), list);

    const char *default_name = "default";
    GtkWidget *default_row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    GtkWidget *default_label = gtk_label_new("Default");
    gtk_widget_set_hexpand(default_label, TRUE);
    gtk_widget_set_halign(default_label, GTK_ALIGN_START);
    GtkWidget *default_open = gtk_button_new_with_label(
        g_str_equal(browser->profile_name, "default") ? "Current" : "Open");
    gtk_widget_set_sensitive(default_open,
        !g_str_equal(browser->profile_name, "default"));
    g_object_set_data_full(G_OBJECT(default_open), "profile-name",
                           g_strdup(default_name), g_free);
    g_signal_connect(default_open, "clicked",
                     G_CALLBACK(profile_launch_clicked), context);
    gtk_box_append(GTK_BOX(default_row), default_label);
    gtk_box_append(GTK_BOX(default_row), default_open);
    gtk_list_box_append(GTK_LIST_BOX(list), default_row);

    char *profiles_path = g_build_filename(g_get_user_data_dir(),
        "search-linux", "profiles", NULL);
    GDir *dir = g_dir_open(profiles_path, 0, NULL);
    const char *entry;
    while (dir && (entry = g_dir_read_name(dir))) {
        if (!profile_name_is_valid(entry) || g_str_equal(entry, "default"))
            continue;
        char *path = g_build_filename(profiles_path, entry, NULL);
        gboolean is_dir = g_file_test(path, G_FILE_TEST_IS_DIR);
        g_free(path);
        if (!is_dir) continue;
        GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
        char *label_text = g_strdup(entry);
        GtkWidget *label = gtk_label_new(label_text);
        g_free(label_text);
        gtk_widget_set_hexpand(label, TRUE);
        gtk_widget_set_halign(label, GTK_ALIGN_START);
        gboolean active = g_str_equal(browser->profile_name, entry);
        GtkWidget *open = gtk_button_new_with_label(active ? "Current" : "Open");
        gtk_widget_set_sensitive(open, !active);
        g_object_set_data_full(G_OBJECT(open), "profile-name",
                               g_strdup(entry), g_free);
        g_signal_connect(open, "clicked",
                         G_CALLBACK(profile_launch_clicked), context);
        gtk_box_append(GTK_BOX(row), label);
        if (!active) {
            GtkWidget *rename = gtk_button_new_with_label("Rename");
            g_object_set_data_full(G_OBJECT(rename), "profile-name",
                                   g_strdup(entry), g_free);
            g_signal_connect(rename, "clicked",
                G_CALLBACK(profile_rename_clicked), context);
            gtk_box_append(GTK_BOX(row), rename);
            GtkWidget *remove = gtk_button_new_with_label("Delete");
            g_object_set_data_full(G_OBJECT(remove), "profile-name",
                                   g_strdup(entry), g_free);
            g_signal_connect(remove, "clicked",
                G_CALLBACK(profile_delete_clicked), context);
            gtk_box_append(GTK_BOX(row), remove);
        }
        gtk_box_append(GTK_BOX(row), open);
        gtk_list_box_append(GTK_LIST_BOX(list), row);
    }
    if (dir) g_dir_close(dir);
    g_free(profiles_path);

    GtkWidget *create_label = gtk_label_new("Create and open a profile");
    gtk_label_set_xalign(GTK_LABEL(create_label), 0.0f);
    gtk_box_append(GTK_BOX(root), create_label);
    context->entry = gtk_entry_new();
    gtk_entry_set_placeholder_text(GTK_ENTRY(context->entry), "e.g. work");
    gtk_box_append(GTK_BOX(root), context->entry);
    GtkWidget *create = gtk_button_new_with_label("Create and open");
    gtk_widget_set_halign(create, GTK_ALIGN_END);
    gtk_box_append(GTK_BOX(root), create);
    context->status = gtk_label_new(
        "Switching opens another window; it does not close this profile.");
    gtk_label_set_wrap(GTK_LABEL(context->status), TRUE);
    gtk_label_set_xalign(GTK_LABEL(context->status), 0.0f);
    gtk_box_append(GTK_BOX(root), context->status);
    g_signal_connect(create, "clicked", G_CALLBACK(profile_create_clicked), context);
    g_object_set_data_full(G_OBJECT(window), "profile-dialog", context, g_free);
    gtk_window_present(GTK_WINDOW(window));
}

static void show_password_manager(GtkButton *button, Browser *browser) {
    (void)button;
    WebKitWebView *view = current_view(browser);
    const char *uri = view ? webkit_web_view_get_uri(view) : NULL;
    passwords_show(GTK_WINDOW(browser->window), uri, view, browser->profile_name);
}



static void downloads_changed(gpointer data, const char *message) {
    Browser *profile = data;
    Browser *browser = profile->downloads.window ? profile->downloads_owner : active_browser(profile);
    if (!browser || browser->closing) return;
    save_session(browser);
    if (message) gtk_label_set_text(GTK_LABEL(browser->status), message);
}

static gboolean retry_download(gpointer data, DownloadItem *item) {
    Browser *browser = ((Browser *)data)->downloads_owner;
    if (!browser || browser->closing) return FALSE;
    BrowserTab *tab = front_tab(browser);
    if (!tab || !tab->view || g_strcmp0(tab->state->space_id, item->space) ||
        (tab->state->private_tab ? tab->id : 0) != item->private_tab) return FALSE;
    g_autoptr(WebKitDownload) retry = webkit_web_view_download_uri(tab->view, item->url);
    return retry != NULL;
}

static void show_downloads(GtkButton *button, Browser *browser) {
    (void)button;
    Browser *profile = browser->profile;
    BrowserTab *front = front_tab(browser);
    if (!front) return;
    if (profile->downloads_owner != browser) downloads_close(&profile->downloads);
    profile->downloads_owner = browser;
    downloads_scope(&profile->downloads, front->state->private_tab ? front->id : 0, front->state->space_id);
    downloads_open(&profile->downloads, GTK_WINDOW(browser->window));
}

static void download_started(WebKitNetworkSession *session, WebKitDownload *download,
                             Browser *browser) {
    BrowserTab *source = tab_for_view(webkit_download_get_web_view(download));
    browser = source ? source->browser : active_browser(browser);
    if (!browser || browser->closing) {
        webkit_download_cancel(download);
        return;
    }
    Space *space = source ? spaces_find(browser->spaces, source->state->space_id) : browser->spaces->active;
    const char *dir = space ? space->download_dir : NULL;
    if (!dir || !g_file_test(dir, G_FILE_TEST_IS_DIR))
        dir = g_get_user_special_dir(G_USER_DIRECTORY_DOWNLOAD);
    if (!dir) dir = g_get_home_dir();
    g_mkdir_with_parents(dir, 0700);

    int private_tab = webkit_network_session_is_ephemeral(session) ? (source ? source->id : -1) : 0;
    downloads_start(&browser->profile->downloads, download, dir, space ? space->id : NULL, private_tab);
}

static void reader_finished(GObject *object, GAsyncResult *result,
                            gpointer user_data) {
    Browser *browser = user_data;
    GError *error = NULL;
    JSCValue *value = webkit_web_view_evaluate_javascript_finish(
        WEBKIT_WEB_VIEW(object), result, &error);
    if (browser->closing || !tab_for_view(WEBKIT_WEB_VIEW(object))) {
        g_clear_object(&value);
        g_clear_error(&error);
        return;
    }
    char *content = value ? jsc_value_to_string(value) : NULL;

    GtkWidget *window = gtk_window_new();
    gtk_window_set_title(GTK_WINDOW(window), "Reader");
    gtk_window_set_default_size(GTK_WINDOW(window), 780, 860);
    gtk_window_set_transient_for(GTK_WINDOW(window), GTK_WINDOW(browser->window));
    gtk_window_set_destroy_with_parent(GTK_WINDOW(window), TRUE);

    GtkWidget *root = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    GtkWidget *header = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
    gtk_widget_set_margin_start(header, 28);
    gtk_widget_set_margin_end(header, 28);
    gtk_widget_set_margin_top(header, 22);
    gtk_widget_set_margin_bottom(header, 14);

    WebKitWebView *source_view = WEBKIT_WEB_VIEW(object);
    const char *page_title = webkit_web_view_get_title(source_view);
    const char *page_uri = webkit_web_view_get_uri(source_view);
    GtkWidget *title = gtk_label_new(page_title && *page_title
        ? page_title : "Reader view");
    gtk_label_set_xalign(GTK_LABEL(title), 0.0f);
    gtk_label_set_wrap(GTK_LABEL(title), TRUE);
    gtk_label_set_selectable(GTK_LABEL(title), TRUE);
    PangoAttrList *title_attrs = pango_attr_list_new();
    pango_attr_list_insert(title_attrs, pango_attr_scale_new(1.55f));
    pango_attr_list_insert(title_attrs, pango_attr_weight_new(PANGO_WEIGHT_BOLD));
    gtk_label_set_attributes(GTK_LABEL(title), title_attrs);
    pango_attr_list_unref(title_attrs);
    gtk_box_append(GTK_BOX(header), title);

    GtkWidget *source = gtk_label_new(page_uri ? page_uri : "");
    gtk_label_set_xalign(GTK_LABEL(source), 0.0f);
    gtk_label_set_ellipsize(GTK_LABEL(source), PANGO_ELLIPSIZE_MIDDLE);
    gtk_label_set_selectable(GTK_LABEL(source), TRUE);
    gtk_widget_add_css_class(source, "dim-label");
    gtk_box_append(GTK_BOX(header), source);
    gtk_box_append(GTK_BOX(root), header);

    GtkWidget *separator = gtk_separator_new(GTK_ORIENTATION_HORIZONTAL);
    gtk_box_append(GTK_BOX(root), separator);

    GtkWidget *scroll = gtk_scrolled_window_new();
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroll),
        GTK_POLICY_AUTOMATIC, GTK_POLICY_AUTOMATIC);
    gtk_widget_set_vexpand(scroll, TRUE);
    GtkWidget *text = gtk_text_view_new();
    gtk_text_view_set_wrap_mode(GTK_TEXT_VIEW(text), GTK_WRAP_WORD_CHAR);
    gtk_text_view_set_editable(GTK_TEXT_VIEW(text), FALSE);
    gtk_text_view_set_cursor_visible(GTK_TEXT_VIEW(text), FALSE);
    gtk_text_view_set_left_margin(GTK_TEXT_VIEW(text), 34);
    gtk_text_view_set_right_margin(GTK_TEXT_VIEW(text), 34);
    gtk_text_view_set_top_margin(GTK_TEXT_VIEW(text), 26);
    gtk_text_view_set_bottom_margin(GTK_TEXT_VIEW(text), 34);
    gtk_text_view_set_pixels_above_lines(GTK_TEXT_VIEW(text), 5);
    gtk_text_view_set_pixels_below_lines(GTK_TEXT_VIEW(text), 7);
    gtk_text_buffer_set_text(gtk_text_view_get_buffer(GTK_TEXT_VIEW(text)),
        content && *content ? content :
        (error ? error->message : "No readable article text was found."), -1);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll), text);
    gtk_box_append(GTK_BOX(root), scroll);
    gtk_window_set_child(GTK_WINDOW(window), root);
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
        "(()=>{"
        "const bad='nav,header,footer,aside,form,button,dialog,[role=navigation],"
        "[role=banner],[role=contentinfo],[aria-hidden=true],. 광고,.ad,.ads,"
        ".advert,.advertisement,.sidebar,.comments,.cookie,.newsletter,.social';"
        "const candidates=[...document.querySelectorAll('article,main,[role=main]')];"
        "let root=candidates.sort((a,b)=>"
        "(b.querySelectorAll('p').length*180+b.innerText.length)-"
        "(a.querySelectorAll('p').length*180+a.innerText.length))[0]||document.body;"
        "root=root.cloneNode(true);"
        "root.querySelectorAll('script,style,noscript,svg,canvas,iframe,video,audio,"
        "nav,header,footer,aside,form,button,[role=navigation],[role=banner],"
        "[role=contentinfo],[aria-hidden=true],.ad,.ads,.advert,.advertisement,"
        ".sidebar,.comments,.cookie,.newsletter,.social').forEach(e=>e.remove());"
        "const out=[];const seen=new Set();"
        "const nodes=root.querySelectorAll('h1,h2,h3,p,blockquote,li,pre');"
        "for(const e of nodes){"
        "const t=(e.innerText||e.textContent||'').replace(/\\s+/g,' ').trim();"
        "if(!t||t.length<2||seen.has(t))continue;seen.add(t);"
        "if(e.matches('h1'))out.push('\\n'+t.toUpperCase()+'\\n');"
        "else if(e.matches('h2,h3'))out.push('\\n'+t+'\\n');"
        "else if(e.matches('li'))out.push('• '+t);"
        "else if(e.matches('blockquote'))out.push('“'+t+'”');"
        "else out.push(t);"
        "if(out.join('\\n').length>55000)break;"
        "}"
        "let text=out.join('\\n\\n').replace(/\\n{3,}/g,'\\n\\n').trim();"
        "if(!text)text=(root.innerText||'').trim();"
        "return text.slice(0,60000);"
        "})()";
    webkit_web_view_evaluate_javascript(view, script, -1, NULL, NULL, NULL,
                                        reader_finished, browser);
}

static void curtain_result(WebKitWebView *view, const char *group, CurtainAction action,
                           const char *selector) {
    BrowserTab *tab = tab_for_view(view);
    if (!tab || tab->browser->closing || tab != current_tab(tab->browser) ||
        !group || g_strcmp0(group, tab->site_group)) return;
    Browser *browser = tab->browser;
    GtkLabel *status = GTK_LABEL(browser->status);
    if (action == CURTAIN_PICK) {
        gtk_label_set_text(status, "Click to hide · ↑ Parent · ↓ Original · Esc Cancel");
        curtain_pick(view, group, curtain_result);
        return;
    }
    if (action == CURTAIN_CANCEL) {
        gtk_label_set_text(status, "No element selected");
        return;
    }
    GKeyFile *settings = tab_settings(tab);
    gboolean changed = action == CURTAIN_ADD ? element_rule_add(settings, group, selector) :
        element_rule_remove(settings, group, selector);
    if (!changed) {
        gtk_label_set_text(status, "No change. Check the selector or the list of hidden elements.");
        return;
    }
    int count = gtk_notebook_get_n_pages(GTK_NOTEBOOK(browser->tabs));
    for (int i = 0; i < count; i++) {
        BrowserTab *other = tab_at(browser, i);
        if (other->view && settings == tab_settings(other) && g_strcmp0(group, other->site_group) == 0)
            curtain_apply(other->view, settings, group, other->state->uri);
    }
    if (!tab->state->private_tab) save_session(browser);
    gtk_label_set_text(status, action == CURTAIN_RESTORE ? "Hidden elements updated" :
        tab->state->private_tab ? "Hidden in this private tab" : "Hidden on this site · Ctrl+Shift+U to review");
}

static void show_element_hider(GtkButton *button, Browser *browser) {
    (void)button;
    BrowserTab *tab = current_tab(browser);
    if (!tab || !tab->view || !tab->site_group) {
        gtk_label_set_text(GTK_LABEL(browser->status), "Open a website to choose an element");
        return;
    }
    if (curtain_cancel(tab->view)) {
        gtk_label_set_text(GTK_LABEL(browser->status), "");
        return;
    }
    curtain_result(tab->view, tab->site_group, CURTAIN_PICK, NULL);
}

static void show_hidden_elements(GtkButton *button, Browser *browser) {
    (void)button;
    BrowserTab *tab = current_tab(browser);
    if (!tab || !tab->view || !tab->site_group) {
        gtk_label_set_text(GTK_LABEL(browser->status), "Open a website to review hidden elements");
        return;
    }
    curtain_cancel(tab->view);
    curtain_manage(tab->view, GTK_WINDOW(browser->window), tab_settings(tab), tab->site_group,
                   curtain_result);
}

static void navigate(Browser *browser, const char *text) {
    WebKitWebView *view = front_view(browser);
    if (!view) return;
    g_autofree char *uri = address_resolve(text, browser->search_engine, TRUE);
    if (uri)
        webkit_web_view_load_uri(view, uri);
    else
        gtk_label_set_text(GTK_LABEL(browser->status), "Check the address or local file path");
}

static Suggestions *lookup_suggestions(gpointer data, const char *query, gboolean tabs_only) {
    Browser *browser = data;
    BrowserTab *active = current_tab(browser);
    Suggestions *matches = suggestions_new(query, active && active->state->private_tab, tabs_only);
    int count = gtk_notebook_get_n_pages(GTK_NOTEBOOK(browser->tabs));
    for (int i = 0; i < count; i++) {
        BrowserTab *tab = tab_at(browser, i);
        if (!tab_in_space(tab) || (tab == active && !tabs_only)) continue;
        SessionTab *state = tab->state;
        const char *title = state->title ? state->title :
            g_str_equal(state->uri, "about:blank") ? "New tab" : state->uri;
        suggestions_add_tab(matches, tab->id, title, state->uri,
                            state->group, state->private_tab, tab->state->last_used);
    }
    suggestions_finish(matches, browser->state);
    return matches;
}

static void commit_suggestion(gpointer data, int id, const char *uri) {
    Browser *browser = data;
    if (id) {
        BrowserTab *tab = tab_by_id(browser, id);
        if (tab) select_tab(tab);
    } else if (uri) {
        navigate(browser, uri);
    }
    if (front_view(browser)) gtk_widget_grab_focus(GTK_WIDGET(front_view(browser)));
}

static void edit_address(GtkButton *button, Browser *browser) {
    (void)button;
    BrowserTab *tab = front_tab(browser);
    if (!tab) return;
    const char *uri = tab->state->uri;
    omnibox_open(&browser->omnibox, OMNI_ADDRESS, g_str_equal(uri, "about:blank") ? "" : uri);
}

static void search_tabs(GtkButton *button, Browser *browser) {
    (void)button;
    omnibox_open(&browser->omnibox, OMNI_TABS, "");
}

static void go_back(GtkButton *button, Browser *browser) {
    (void)button;
    WebKitWebView *view = front_view(browser);
    if (view && webkit_web_view_can_go_back(view)) webkit_web_view_go_back(view);
}

static void go_forward(GtkButton *button, Browser *browser) {
    (void)button;
    WebKitWebView *view = front_view(browser);
    if (view && webkit_web_view_can_go_forward(view)) webkit_web_view_go_forward(view);
}

static void reload_page(GtkButton *button, Browser *browser) {
    (void)button;
    WebKitWebView *view = front_view(browser);
    if (view) webkit_web_view_reload(view);
}

static void add_tab(Browser *browser, const char *uri);
static void new_private_tab(GtkButton *button, Browser *browser);

static guint pinned_tab_count(Browser *browser) {
    guint count = 0;
    int pages = gtk_notebook_get_n_pages(GTK_NOTEBOOK(browser->tabs));
    for (int i = 0; i < pages; i++) {
        GtkWidget *page = gtk_notebook_get_nth_page(GTK_NOTEBOOK(browser->tabs), i);
        if (GPOINTER_TO_INT(g_object_get_data(G_OBJECT(page), "pinned"))) count++;
    }
    return count;
}

static void set_tab_pinned(BrowserTab *tab, gboolean pinned) {
    Browser *browser = tab->browser;
    tab->state->pinned = pinned;
    g_object_set_data(G_OBJECT(tab->page), "pinned", GINT_TO_POINTER(pinned));
    if (pinned) gtk_widget_add_css_class(tab->pin, "accent");
    else gtk_widget_remove_css_class(tab->pin, "accent");
    gtk_widget_set_tooltip_text(tab->pin, pinned ? "Unpin tab" : "Pin tab");
    if (browser->restoring) return;
    int target = (int)pinned_tab_count(browser) - (pinned ? 1 : 0);
    if (target != tab_position(tab))
        gtk_notebook_reorder_child(GTK_NOTEBOOK(browser->tabs), tab->page, target);
    else
        tab_sidebar_refresh(&browser->sidebar);
    save_session(browser);
}

static void toggle_pin_tab(GtkButton *button, GtkWidget *page) {
    (void)button;
    BrowserTab *tab = tab_for_page(page);
    if (tab) set_tab_pinned(tab, !tab->state->pinned);
}

static void park_preview(BrowserTab *tab, gboolean parked) {
    if (tab->preview_parked == parked || !tab->view) return;
    tab->preview_parked = parked;
    webkit_web_view_set_is_muted(tab->view, parked || tab->muted);
    if (!parked) return;
    /* A parked preview cannot keep capturing behind another page. */
    if (webkit_web_view_get_camera_capture_state(tab->view) != WEBKIT_MEDIA_CAPTURE_STATE_NONE)
        webkit_web_view_set_camera_capture_state(tab->view, WEBKIT_MEDIA_CAPTURE_STATE_NONE);
    if (webkit_web_view_get_microphone_capture_state(tab->view) != WEBKIT_MEDIA_CAPTURE_STATE_NONE)
        webkit_web_view_set_microphone_capture_state(tab->view, WEBKIT_MEDIA_CAPTURE_STATE_NONE);
    if (webkit_web_view_get_display_capture_state(tab->view) != WEBKIT_MEDIA_CAPTURE_STATE_NONE)
        webkit_web_view_set_display_capture_state(tab->view, WEBKIT_MEDIA_CAPTURE_STATE_NONE);
}

static void follow_preview(Browser *browser) {
    BrowserTab *parent = current_tab(browser);
    if (!parent || browser->closing) return;
    BrowserTab *top = NULL;
    int count = gtk_notebook_get_n_pages(GTK_NOTEBOOK(browser->tabs));
    for (int i = 0; i < count; i++) {
        BrowserTab *tab = tab_at(browser, i);
        if (!tab->preview_parent || !tab->view) continue;
        if (tab->preview_parent == parent->id && gtk_widget_get_visible(GTK_WIDGET(tab->view)) &&
            (!top || tab->id > top->id)) {
            if (top) park_preview(top, TRUE);
            top = tab;
        } else park_preview(tab, TRUE);
    }
    if (top) park_preview(top, FALSE);
    link_preview_present(&browser->preview, top ? top->view : NULL);
    BrowserTab *front = top ? top : parent;
    if (browser->profile->downloads_owner == browser)
        downloads_scope(&browser->profile->downloads, front->state->private_tab ? front->id : 0,
                        front->state->space_id);
}

static void discard_previews(Browser *browser, int parent_id) {
    GtkNotebook *tabs = GTK_NOTEBOOK(browser->tabs);
    for (int i = gtk_notebook_get_n_pages(tabs) - 1; i >= 0; i--) {
        BrowserTab *tab = tab_at(browser, i);
        if (tab->preview_parent == parent_id) gtk_notebook_remove_page(tabs, i);
    }
}

static void preview_action(gpointer data, gboolean keep) {
    Browser *browser = data;
    BrowserTab *tab = tab_for_view(link_preview_view(&browser->preview));
    BrowserTab *parent = current_tab(browser);
    if (!parent || !tab || tab->preview_parent != parent->id || browser->closing) return;
    GtkNotebook *tabs = GTK_NOTEBOOK(browser->tabs);
    if (!keep) {
        gtk_notebook_remove_page(tabs, tab_position(tab));
        follow_preview(browser);
        if (!link_preview_view(&browser->preview) && parent->view)
            gtk_widget_grab_focus(GTK_WIDGET(parent->view));
        return;
    }

    /* Move the running page, including history, form data and scroll. */
    g_autoptr(WebKitWebView) view = g_object_ref(tab->view);
    gtk_stack_remove(browser->preview.stack, GTK_WIDGET(view));
    gtk_stack_add_child(browser->split.stack, GTK_WIDGET(view));
    tab->preview_parent = 0;
    gtk_widget_set_visible(tab->page, TRUE);
    gtk_notebook_reorder_child(tabs, tab->page, MAX((int)pinned_tab_count(browser), tab_position(parent) + 1));
    if (!tab->state->private_tab && !g_key_file_get_boolean(browser->state, "settings", "pause-history", NULL)) {
        history_visit(browser->state, tab->state->uri);
        history_set_title(browser->state, tab->state->uri, tab->state->title);
    }
    tab_sidebar_refresh(&browser->sidebar);
    select_tab(tab);
    save_session(browser);
}

static void close_tab(GtkButton *button, GtkWidget *page) {
    (void)button;
    BrowserTab *tab = tab_for_page(page);
    if (!tab) return;
    Browser *browser = tab->browser;
    GtkNotebook *tabs = GTK_NOTEBOOK(browser->tabs);
    if (tab->preview_parent) {
        int position = tab_position(tab);
        if (position >= 0) gtk_notebook_remove_page(tabs, position);
        follow_preview(browser);
        return;
    }
    discard_previews(browser, tab->id);
    int index = tab_position(tab);
    if (index < 0) return;
    tab_remember_closed(&browser->closed_tabs, tab->state);
    if (tab == current_tab(browser) && tab->view) {
        GtkWidget *neighbor = split_view_adjacent(&browser->split, GTK_WIDGET(tab->view), 1);
        if (!neighbor) neighbor = split_view_adjacent(&browser->split, GTK_WIDGET(tab->view), -1);
        if (neighbor) select_tab(tab_for_view(WEBKIT_WEB_VIEW(neighbor)));
    }
    gtk_notebook_remove_page(tabs, index);
    if (!tab_in_space(current_tab(browser)))
        add_tab(browser, browser->use_homepage_new_tabs && browser->homepage && *browser->homepage
            ? browser->homepage : "about:blank");
    save_session(browser);
}

static void reopen_tab(GtkButton *button, Browser *browser) {
    (void)button;
    for (GList *link = browser->closed_tabs.head; link; link = link->next) {
        SessionTab *state = link->data;
        if (g_strcmp0(state->space_id, browser->spaces->active->id) != 0) continue;
        g_queue_delete_link(&browser->closed_tabs, link);
        open_tab(browser, state, TRUE);
        session_tab_free(state);
        return;
    }
    gtk_label_set_text(GTK_LABEL(browser->status), "No recently closed tabs");
}

static void duplicate_tab(GtkButton *button, Browser *browser) {
    (void)button;
    BrowserTab *tab = current_tab(browser);
    if (!tab) return;
    g_autoptr(SessionTab) state = session_tab_copy(tab->state);
    state->pinned = FALSE;
    open_tab(browser, state, TRUE);
}

static void login_form_check_finished(GObject *object, GAsyncResult *result,
                                      gpointer user_data) {
    Browser *browser = user_data;
    GError *error = NULL;
    JSCValue *value = webkit_web_view_evaluate_javascript_finish(
        WEBKIT_WEB_VIEW(object), result, &error);
    if (!browser->closing && value && jsc_value_to_boolean(value) &&
        WEBKIT_WEB_VIEW(object) == front_view(browser))
        gtk_label_set_text(GTK_LABEL(browser->status),
            "Login form detected — open Passwords in the browser menu to retrieve a saved login");
    if (value) g_object_unref(value);
    g_clear_error(&error);
}

static void page_load_changed(WebKitWebView *view, WebKitLoadEvent event,
                              Browser *browser) {
    BrowserTab *tab = tab_for_view(view);
    if (!tab || browser->closing) return;
    if (event == WEBKIT_LOAD_STARTED) curtain_cancel(view);
    tab_sleep_loaded(view, &tab->sleep, event);
    if (tab->preview_parent) link_preview_update(&browser->preview, view);
    if (event != WEBKIT_LOAD_FINISHED) return;
    const char *uri = webkit_web_view_get_uri(view);
    if (!uri || (!g_str_has_prefix(uri, "https://") &&
                 !g_str_has_prefix(uri, "http://"))) return;
    const char *script =
        "(()=>Array.from(document.querySelectorAll('input[type=password]'))"
        ".some(e=>e.offsetWidth>0&&e.offsetHeight>0&&!e.disabled))()";
    webkit_web_view_evaluate_javascript(view, script, -1, NULL, NULL, NULL,
        login_form_check_finished, browser);
}

static gboolean view_is_private(WebKitWebView *view) {
    return view && GPOINTER_TO_INT(g_object_get_data(G_OBJECT(view), "private-tab"));
}

static void add_tab(Browser *browser, const char *uri) {
    add_tab_full(browser, uri, FALSE);
}

typedef struct {
    Browser *browser;
    WebKitPermissionRequest *request;
    GtkWidget *window;
    char *origin;
    char *permission_key;
    gboolean private_tab;
} PermissionPromptContext;

static char *permission_group_for_origin(const char *origin) {
    char *hash = g_compute_checksum_for_string(G_CHECKSUM_SHA256, origin, -1);
    char *group = g_strdup_printf("site-permissions-%s", hash);
    g_free(hash);
    return group;
}

static char *permission_display_name(const char *type_name) {
    if (g_strrstr(type_name, "Geolocation")) return g_strdup("Location");
    if (g_strrstr(type_name, "Notification")) return g_strdup("Notifications");
    if (g_strrstr(type_name, "UserMedia")) return g_strdup("Camera / microphone");
    if (g_strrstr(type_name, "Clipboard")) return g_strdup("Clipboard access");
    if (g_strrstr(type_name, "DeviceInfo")) return g_strdup("Device information");
    if (g_strrstr(type_name, "PointerLock")) return g_strdup("Pointer lock");
    return g_strdup("Browser feature");
}

static void permission_prompt_finish(GtkButton *button, gpointer user_data) {
    PermissionPromptContext *context = user_data;
    gboolean allow = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(button), "allow"));
    if (allow) webkit_permission_request_allow(context->request);
    else webkit_permission_request_deny(context->request);

    if (!context->private_tab) {
        char *group = permission_group_for_origin(context->origin);
        g_key_file_set_string(context->browser->state, group, "origin",
                              context->origin);
        g_key_file_set_boolean(context->browser->state, group,
                               context->permission_key, allow);
        save_session(context->browser);
        g_free(group);
    }
    gtk_window_destroy(GTK_WINDOW(context->window));
    g_object_unref(context->request);
    g_free(context->origin);
    g_free(context->permission_key);
    g_free(context);
}

static gboolean permission_prompt_window_close(GtkWindow *window,
                                               PermissionPromptContext *context) {
    (void)window;
    webkit_permission_request_deny(context->request);
    g_object_unref(context->request);
    g_free(context->origin);
    g_free(context->permission_key);
    g_free(context);
    return FALSE;
}

static gboolean permission_request(WebKitWebView *view,
                                   WebKitPermissionRequest *request,
                                   Browser *browser) {
    const char *uri = webkit_web_view_get_uri(view);
    GError *error = NULL;
    GUri *parsed = uri ? g_uri_parse(uri, G_URI_FLAGS_PARSE_RELAXED, &error) : NULL;
    const char *scheme = parsed ? g_uri_get_scheme(parsed) : NULL;
    const char *host = parsed ? g_uri_get_host(parsed) : NULL;
    if (!scheme || !host || !*host) {
        webkit_permission_request_deny(request);
        if (parsed) g_uri_unref(parsed);
        g_clear_error(&error);
        return TRUE;
    }
    char *origin = g_strdup_printf("%s://%s%s%d",
        scheme, host, g_uri_get_port(parsed) > 0 ? ":" : "",
        g_uri_get_port(parsed) > 0 ? g_uri_get_port(parsed) : 0);
    if (g_uri_get_port(parsed) <= 0) {
        g_free(origin);
        origin = g_strdup_printf("%s://%s", scheme, host);
    }
    g_uri_unref(parsed);
    g_clear_error(&error);

    const char *type_name = G_OBJECT_TYPE_NAME(request);
    char *group = permission_group_for_origin(origin);
    gboolean private_tab = view_is_private(view);
    if (!private_tab && g_key_file_has_key(browser->state, group, type_name, NULL)) {
        gboolean allowed = g_key_file_get_boolean(browser->state, group,
                                                   type_name, NULL);
        if (allowed) webkit_permission_request_allow(request);
        else webkit_permission_request_deny(request);
        g_free(group);
        g_free(origin);
        return TRUE;
    }
    g_free(group);

    char *feature = permission_display_name(type_name);
    GtkWidget *window = gtk_window_new();
    gtk_window_set_title(GTK_WINDOW(window), "Site permission request");
    gtk_window_set_default_size(GTK_WINDOW(window), 420, 190);
    gtk_window_set_transient_for(GTK_WINDOW(window), GTK_WINDOW(browser->window));
    gtk_window_set_destroy_with_parent(GTK_WINDOW(window), TRUE);
    gtk_window_set_modal(GTK_WINDOW(window), TRUE);
    GtkWidget *root = gtk_box_new(GTK_ORIENTATION_VERTICAL, 10);
    gtk_widget_set_margin_start(root, 16);
    gtk_widget_set_margin_end(root, 16);
    gtk_widget_set_margin_top(root, 16);
    gtk_widget_set_margin_bottom(root, 16);
    gtk_window_set_child(GTK_WINDOW(window), root);
    char *message = g_strdup_printf("%s is requesting %s.", origin, feature);
    GtkWidget *label = gtk_label_new(message);
    gtk_label_set_wrap(GTK_LABEL(label), TRUE);
    gtk_box_append(GTK_BOX(root), label);
    GtkWidget *hint = gtk_label_new(private_tab
        ? "This decision will not be saved in private browsing."
        : "Your choice will be remembered for this site.");
    gtk_box_append(GTK_BOX(root), hint);
    GtkWidget *actions = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_widget_set_halign(actions, GTK_ALIGN_END);
    GtkWidget *deny = gtk_button_new_with_label("Deny");
    GtkWidget *allow = gtk_button_new_with_label("Allow");
    gtk_box_append(GTK_BOX(actions), deny);
    gtk_box_append(GTK_BOX(actions), allow);
    gtk_box_append(GTK_BOX(root), actions);

    PermissionPromptContext *context = g_new0(PermissionPromptContext, 1);
    context->browser = browser;
    context->request = g_object_ref(request);
    context->window = window;
    context->origin = origin;
    context->permission_key = g_strdup(type_name);
    context->private_tab = private_tab;
    g_object_set_data(G_OBJECT(deny), "allow", GINT_TO_POINTER(FALSE));
    g_object_set_data(G_OBJECT(allow), "allow", GINT_TO_POINTER(TRUE));
    g_signal_connect(deny, "clicked", G_CALLBACK(permission_prompt_finish), context);
    g_signal_connect(allow, "clicked", G_CALLBACK(permission_prompt_finish), context);
    g_signal_connect(window, "close-request",
                     G_CALLBACK(permission_prompt_window_close), context);
    gtk_window_present(GTK_WINDOW(window));
    g_free(message);
    g_free(feature);
    return TRUE;
}

static void update_view_preferences(Browser *browser, WebKitWebView *view) {
    WebKitSettings *settings = webkit_web_view_get_settings(view);
    webkit_settings_set_enable_back_forward_navigation_gestures(settings,
        !g_key_file_get_boolean(browser->state, "settings", "disable-gestures", NULL));
    webkit_settings_set_javascript_can_open_windows_automatically(settings, browser->allow_popups);
}

static void refresh_view_preferences(Browser *browser) {
    int count = gtk_notebook_get_n_pages(GTK_NOTEBOOK(browser->tabs));
    for (int i = 0; i < count; i++) {
        WebKitWebView *view = tab_at(browser, i)->view;
        if (view) update_view_preferences(browser, view);
    }
}

static void popup_setting_toggled(GtkCheckButton *button, Browser *browser) {
    browser->allow_popups = gtk_check_button_get_active(button);
    refresh_view_preferences(browser);
    g_key_file_set_boolean(browser->state, "settings", "allow-popups",
                           browser->allow_popups);
    save_session(browser);
    gtk_label_set_text(GTK_LABEL(browser->status), browser->allow_popups
        ? "Pop-ups are allowed in new tabs" : "Pop-ups are blocked");
}

typedef struct {
    Browser *browser;
    char *group;
    GtkWidget *row;
} SitePermissionRowContext;

static void site_permission_row_context_free(gpointer data) {
    SitePermissionRowContext *context = data;
    if (!context) return;
    g_free(context->group);
    g_free(context);
}

static void forget_site_permissions(GtkButton *button, gpointer user_data) {
    (void)button;
    SitePermissionRowContext *context = user_data;
    g_key_file_remove_group(context->browser->state, context->group, NULL);
    save_session(context->browser);
    gtk_label_set_text(GTK_LABEL(context->browser->status),
                       "Saved permissions forgotten for this site");
    GtkWidget *parent = gtk_widget_get_parent(context->row);
    if (parent && GTK_IS_LIST_BOX(parent))
        gtk_list_box_remove(GTK_LIST_BOX(parent), context->row);
}

static void clear_site_permissions(GtkButton *button, Browser *browser) {
    (void)button;
    gsize count = 0;
    char **groups = g_key_file_get_groups(browser->state, &count);
    for (gsize i = 0; groups && i < count; i++)
        if (g_str_has_prefix(groups[i], "site-permissions-"))
            g_key_file_remove_group(browser->state, groups[i], NULL);
    g_strfreev(groups);
    save_session(browser);
    gtk_label_set_text(GTK_LABEL(browser->status), "Saved site permissions cleared");
}

static void show_site_permissions(GtkButton *button, Browser *browser) {
    (void)button;
    GtkWidget *window = gtk_window_new();
    gtk_window_set_title(GTK_WINDOW(window), "Site permissions");
    gtk_window_set_default_size(GTK_WINDOW(window), 560, 460);
    gtk_window_set_transient_for(GTK_WINDOW(window), GTK_WINDOW(browser->window));
    gtk_window_set_destroy_with_parent(GTK_WINDOW(window), TRUE);
    GtkWidget *root = gtk_box_new(GTK_ORIENTATION_VERTICAL, 10);
    gtk_widget_set_margin_start(root, 12);
    gtk_widget_set_margin_end(root, 12);
    gtk_widget_set_margin_top(root, 12);
    gtk_widget_set_margin_bottom(root, 12);
    gtk_window_set_child(GTK_WINDOW(window), root);

    GtkWidget *popups = gtk_check_button_new_with_label(
        "Allow pop-ups without a click");
    gtk_check_button_set_active(GTK_CHECK_BUTTON(popups), browser->allow_popups);
    g_signal_connect(popups, "toggled", G_CALLBACK(popup_setting_toggled), browser);
    gtk_box_append(GTK_BOX(root), popups);
    gtk_box_append(GTK_BOX(root), gtk_label_new(
        "Stored site permissions (location, notifications, camera and microphone, and other WebKit requests):"));

    GtkWidget *scroll = gtk_scrolled_window_new();
    gtk_widget_set_vexpand(scroll, TRUE);
    GtkWidget *list = gtk_list_box_new();
    gtk_list_box_set_selection_mode(GTK_LIST_BOX(list), GTK_SELECTION_NONE);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll), list);
    gtk_box_append(GTK_BOX(root), scroll);

    gsize count = 0;
    char **groups = g_key_file_get_groups(browser->state, &count);
    for (gsize i = 0; groups && i < count; i++) {
        if (!g_str_has_prefix(groups[i], "site-permissions-")) continue;
        char *origin = g_key_file_get_string(browser->state, groups[i], "origin", NULL);
        if (!origin) continue;
        gsize keys_count = 0;
        char **keys = g_key_file_get_keys(browser->state, groups[i], &keys_count, NULL);
        GString *summary = g_string_new(NULL);
        for (gsize k = 0; keys && k < keys_count; k++) {
            if (g_str_equal(keys[k], "origin")) continue;
            gboolean allowed = g_key_file_get_boolean(browser->state,
                groups[i], keys[k], NULL);
            char *feature = permission_display_name(keys[k]);
            if (summary->len) g_string_append(summary, " · ");
            g_string_append_printf(summary, "%s: %s", feature,
                                   allowed ? "Allowed" : "Denied");
            g_free(feature);
        }
        GtkWidget *row = gtk_box_new(GTK_ORIENTATION_VERTICAL, 3);
        GtkWidget *site = gtk_label_new(origin);
        gtk_label_set_xalign(GTK_LABEL(site), 0.0f);
        gtk_widget_add_css_class(site, "heading");
        GtkWidget *details = gtk_label_new(summary->str);
        gtk_label_set_xalign(GTK_LABEL(details), 0.0f);
        gtk_label_set_wrap(GTK_LABEL(details), TRUE);
        gtk_box_append(GTK_BOX(row), site);
        gtk_box_append(GTK_BOX(row), details);
        GtkWidget *row_actions = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
        GtkWidget *forget = gtk_button_new_with_label("Forget site");
        gtk_widget_set_halign(row_actions, GTK_ALIGN_END);
        gtk_box_append(GTK_BOX(row_actions), forget);
        gtk_box_append(GTK_BOX(row), row_actions);
        gtk_list_box_append(GTK_LIST_BOX(list), row);
        SitePermissionRowContext *row_context = g_new0(SitePermissionRowContext, 1);
        row_context->browser = browser;
        row_context->group = g_strdup(groups[i]);
        row_context->row = row;
        g_object_set_data_full(G_OBJECT(forget), "site-permission-context",
                               row_context, site_permission_row_context_free);
        g_signal_connect(forget, "clicked",
                         G_CALLBACK(forget_site_permissions), row_context);
        g_string_free(summary, TRUE);
        g_strfreev(keys);
        g_free(origin);
    }
    g_strfreev(groups);
    GtkWidget *clear = gtk_button_new_with_label("Clear saved site permissions");
    gtk_box_append(GTK_BOX(root), clear);
    g_signal_connect(clear, "clicked", G_CALLBACK(clear_site_permissions), browser);
    gtk_window_present(GTK_WINDOW(window));
}

/* A routed web link is a fresh navigation in the destination's store. Do
 * not give the new page an opener or copy any of the source's history. */
static gboolean route_link(Browser *source, const char *uri, gboolean external) {
    Space *destination = space_route_target(source->spaces, source->state, uri, external);
    if (!destination || source->spaces->active == destination) return FALSE;
    Browser *receiver = source;
    GPtrArray *windows = source->profile->windows;
    for (guint i = 0; i < windows->len; i++) {
        Browser *candidate = g_ptr_array_index(windows, i);
        if (!candidate->closing && candidate->spaces->active == destination) {
            receiver = candidate;
            break;
        }
    }
    g_autoptr(SessionTab) state = session_tab_new(uri, FALSE);
    state->space_id = g_strdup(destination->id);
    BrowserTab *tab = open_tab(receiver, state, FALSE);
    if (receiver->spaces->active == destination) select_tab(tab);
    else {
        receiver->spaces->active = destination;
        present_space(receiver, tab);
    }
    gtk_window_present(GTK_WINDOW(receiver->window));
    return TRUE;
}

static gboolean open_link(WebKitWebView *view, const char *uri, LinkTarget target) {
    BrowserTab *from = tab_for_view(view);
    if (!from || from->browser->closing || !address_is_web(uri)) return FALSE;
    Browser *browser = from->browser;
    if (!tab_in_space(from) && front_tab(browser) != from) return FALSE;
    g_autofree char *url = address_web_only(uri);
    if (!url) return FALSE;
    if (target == LINK_SHIFT) target = g_key_file_get_boolean(browser->state, "settings",
        "disable-link-preview", NULL) ? LINK_FOREGROUND : LINK_PREVIEW;
    if (!from->preview_parent && !from->state->private_tab &&
        (target == LINK_BACKGROUND || target == LINK_FOREGROUND || target == LINK_NEW_WINDOW)
        && route_link(browser, url, FALSE)) return TRUE;
    if (target == LINK_NEW_WINDOW) return FALSE;
    if (target == LINK_PREVIEW) {
        int owner = from->preview_parent ? from->preview_parent : from->id;
        g_autoptr(SessionTab) state = session_tab_new(url, from->state->private_tab);
        BrowserTab *peek = open_tab_shell(browser, state, FALSE, owner);
        ensure_view(peek);
        follow_preview(browser);
        return TRUE;
    }
    if (target == LINK_SPLIT && from->preview_parent) preview_action(browser, TRUE);
    if (target == LINK_SPLIT && split_view_contains(&browser->split, GTK_WIDGET(view)) &&
        browser->split.count == SPLIT_MAX_PAGES) {
        gtk_label_set_text(GTK_LABEL(browser->status), "Split view holds up to four pages");
        return TRUE;
    }
    gboolean private_tab = from->state->private_tab || target == LINK_PRIVATE;
    g_autoptr(SessionTab) state = session_tab_new(url, private_tab);
    BrowserTab *next = open_tab(browser, state, FALSE);
    if (target == LINK_SPLIT && join_split(from, next)) return TRUE;
    if (target == LINK_BACKGROUND) ensure_view(next);
    else select_tab(next);
    return TRUE;
}

static void popup_ready(WebKitWebView *view, Browser *browser) {
    BrowserTab *tab = tab_for_view(view);
    if (!tab || browser->closing) return;
    gtk_widget_set_visible(GTK_WIDGET(view), TRUE);
    if (tab->preview_parent) {
        follow_preview(browser);
        return;
    }
    int opener = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(view), "popup-opener"));
    BrowserTab *current = current_tab(browser);
    if (current && current->id == opener &&
        !g_object_get_data(G_OBJECT(view), "popup-behind")) select_tab(tab);
}

static void popup_closed(WebKitWebView *view, Browser *browser) {
    BrowserTab *tab = tab_for_view(view);
    if (!tab || browser->closing) return;
    int opener = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(view), "popup-opener"));
    if (tab == current_tab(browser)) select_tab(tab_by_id(browser, opener));
    close_tab(NULL, tab->page);
}

static WebKitWebView *create_popup(WebKitWebView *parent, WebKitNavigationAction *action,
                                   Browser *browser) {
    BrowserTab *opener = tab_for_view(parent);
    if (browser->closing || !opener || (!tab_in_space(opener) && front_tab(browser) != opener)) return NULL;
    if (!browser->allow_popups && !webkit_navigation_action_is_user_gesture(action)) {
        if (opener == current_tab(browser))
            gtk_label_set_text(GTK_LABEL(browser->status), "Pop-up blocked");
        return NULL;
    }
    /* WebKit loads the request, including POST bodies, into the related view.
     * A competing about:blank load would break the opener relationship. */
    g_autoptr(SessionTab) state = session_tab_new("about:blank", opener->state->private_tab);
    int owner = link_behind(action) ? 0 : opener->preview_parent;
    BrowserTab *tab = open_tab_shell(browser, state, FALSE, owner);
    create_view(tab, parent);
    WebKitWebView *view = tab->view;
    g_object_set_data(G_OBJECT(view), "popup-opener", GINT_TO_POINTER(opener->id));
    g_object_set_data(G_OBJECT(view), "popup-behind", GINT_TO_POINTER(link_behind(action)));
    g_signal_connect(view, "ready-to-show", G_CALLBACK(popup_ready), browser);
    g_signal_connect(view, "close", G_CALLBACK(popup_closed), browser);
    return g_object_ref(view);
}

static gboolean handle_pdf_response(WebKitWebView *view,
                                      WebKitPolicyDecision *decision,
                                      WebKitPolicyDecisionType type,
                                      Browser *browser) {
    if (type != WEBKIT_POLICY_DECISION_TYPE_RESPONSE) return FALSE;
    WebKitResponsePolicyDecision *response =
        WEBKIT_RESPONSE_POLICY_DECISION(decision);
    if (!webkit_response_policy_decision_is_main_frame_main_resource(response))
        return FALSE;
    WebKitURIResponse *uri_response =
        webkit_response_policy_decision_get_response(response);
    const char *mime = uri_response
        ? webkit_uri_response_get_mime_type(uri_response) : NULL;
    gboolean is_pdf = mime &&
        (g_ascii_strcasecmp(mime, "application/pdf") == 0 ||
         g_ascii_strcasecmp(mime, "application/x-pdf") == 0);
    if (!is_pdf || webkit_response_policy_decision_is_mime_type_supported(response))
        return FALSE;

    webkit_policy_decision_download(decision);
    gtk_label_set_text(GTK_LABEL(browser->status),
        "This WebKit build cannot display the PDF; downloading it instead");
    (void)view;
    return TRUE;
}


static char **extension_json_string_array(JsonObject *object, const char *key) {
    if (!json_object_has_member(object, key)) return NULL;
    JsonNode *node = json_object_get_member(object, key);
    if (!JSON_NODE_HOLDS_ARRAY(node)) return NULL;
    JsonArray *array = json_node_get_array(node);
    guint count = json_array_get_length(array);
    char **values = g_new0(char *, count + 1);
    for (guint i = 0; i < count; i++) {
        const char *value = json_array_get_string_element(array, i);
        if (!value) {
            g_strfreev(values);
            return NULL;
        }
        values[i] = g_strdup(value);
    }
    return values;
}

static char *extension_load_resource(const char *root, const char *relative) {
    if (!relative || !*relative || g_path_is_absolute(relative)) return NULL;
    char **parts = g_strsplit(relative, "/", -1);
    gboolean safe = TRUE;
    for (guint i = 0; parts[i]; i++)
        if (!*parts[i] || g_str_equal(parts[i], ".") ||
            g_str_equal(parts[i], "..") || strchr(parts[i], '\\'))
            safe = FALSE;
    g_strfreev(parts);
    if (!safe) return NULL;

    char *path = g_build_filename(root, relative, NULL);
    GFile *file = g_file_new_for_path(path);
    gboolean regular = g_file_query_file_type(
        file, G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS, NULL) == G_FILE_TYPE_REGULAR;
    g_object_unref(file);
    char *contents = NULL;
    gsize length = 0;
    if (!regular || !g_file_get_contents(path, &contents, &length, NULL) ||
        length > 2 * 1024 * 1024 || !g_utf8_validate(contents, (gssize)length, NULL)) {
        g_free(contents);
        contents = NULL;
    }
    g_free(path);
    return contents;
}

static char *extension_json_string_literal(const char *value) {
    JsonBuilder *builder = json_builder_new();
    json_builder_begin_array(builder);
    json_builder_add_string_value(builder, value ? value : "");
    json_builder_end_array(builder);
    JsonGenerator *generator = json_generator_new();
    JsonNode *node = json_builder_get_root(builder);
    json_generator_set_root(generator, node);
    char *array_json = json_generator_to_data(generator, NULL);
    char *literal = array_json && array_json[0] == '['
        ? g_strndup(array_json + 1, strlen(array_json) - 2) : g_strdup("\"\"");
    g_free(array_json);
    json_node_free(node);
    g_object_unref(generator);
    g_object_unref(builder);
    return literal;
}

static char *extension_runtime_bootstrap(const char *extension_id,
                                         const char *manifest_json) {
    char *id_literal = extension_json_string_literal(extension_id);
    char *manifest_literal = g_strdup(manifest_json ? manifest_json : "{}");
    char *bridge_name = g_strdup_printf("searchExtensionBridge_%s", extension_id);
    char *bridge_literal = extension_json_string_literal(bridge_name);
    char *script = g_strdup_printf(
        "(()=>{const id=%s;const manifest=%s;const bridgeName=%s;"
        "const bridge=()=>window.webkit&&window.webkit.messageHandlers&&window.webkit.messageHandlers[bridgeName];"
        "const changed=[];const messageListeners=[];"
        "const storageCall=(op,payload={})=>{const h=bridge();if(!h)return Promise.reject(new Error('Extension storage bridge unavailable'));"
        "return h.postMessage(Object.assign({op},payload)).then(r=>{if(!r||!r.ok)throw new Error(r&&r.error||'Extension storage failed');"
        "if(r.changes&&Object.keys(r.changes).length)changed.slice().forEach(fn=>{try{fn(r.changes,'local')}catch(e){}});return r.value||{};});};"
        "const local=Object.freeze({get:keys=>storageCall('get',{keys:keys==null?null:typeof keys==='string'?keys:Array.isArray(keys)?keys:Object.keys(keys)}).then(v=>{if(keys&&typeof keys==='object'&&!Array.isArray(keys))for(const k of Object.keys(keys))if(!(k in v))v[k]=keys[k];return v;}),"
        "set:items=>storageCall('set',{items}),remove:keys=>storageCall('remove',{keys}),clear:()=>storageCall('clear')});"
        "const storage=Object.freeze({local,onChanged:Object.freeze({addListener:fn=>{if(typeof fn==='function')changed.push(fn)},removeListener:fn=>{const i=changed.indexOf(fn);if(i>=0)changed.splice(i,1)}})});"
        "const nativeCall=(op,payload={})=>{const h=bridge();if(!h)return Promise.reject(new Error('Extension bridge unavailable'));"
        "return h.postMessage(Object.assign({op},payload)).then(r=>{if(!r||!r.ok)throw new Error(r&&r.error||'Extension request failed');return r.value||{};});};"
        "const onMessage={addListener:fn=>{if(typeof fn==='function'&&!messageListeners.includes(fn))messageListeners.push(fn)},removeListener:fn=>{const i=messageListeners.indexOf(fn);if(i>=0)messageListeners.splice(i,1)},hasListener:fn=>messageListeners.includes(fn),hasListeners:()=>messageListeners.length>0};"
        "const dispatchMessage=(message,sender)=>{for(const fn of messageListeners.slice()){try{const result=fn(message,sender||{id},()=>{});if(result&&typeof result.then==='function')result.catch(()=>{});}catch(e){}}};"
        "const runtime={id,getManifest:()=>JSON.parse(JSON.stringify(manifest)),onMessage,_dispatchMessage:dispatchMessage,"
        "sendMessage:message=>nativeCall('runtime-sendMessage',{message}).then(()=>undefined)};"
        "const api={runtime};if(Array.isArray(manifest.permissions)&&manifest.permissions.includes('storage'))api.storage=storage;"
        "if(Array.isArray(manifest.permissions)&&manifest.permissions.includes('tabs'))api.tabs=Object.freeze({"
        "query:queryInfo=>nativeCall('tabs-query',{queryInfo:queryInfo||{}}).then(v=>v.tabs||[]),"
        "getCurrent:()=>nativeCall('tabs-getCurrent').then(v=>v.tab),"
        "create:createProperties=>nativeCall('tabs-create',createProperties||{}).then(v=>v.tab),"
        "update:(tabId,properties)=>nativeCall('tabs-update',{tabId,properties:properties||{}}).then(v=>v.tab),"
        "remove:tabId=>nativeCall('tabs-remove',{tabId}),"
        "sendMessage:(tabId,message)=>nativeCall('tabs-sendMessage',{tabId,message}).then(()=>undefined)});"
        "if(!globalThis.chrome)Object.defineProperty(globalThis,'chrome',{value:api,configurable:false});"
        "if(!globalThis.browser)Object.defineProperty(globalThis,'browser',{value:api,configurable:false});"
        "})();", id_literal, manifest_literal, bridge_literal);
    g_free(id_literal);
    g_free(manifest_literal);
    g_free(bridge_literal);
    g_free(bridge_name);
    return script;
}


typedef struct {
    Browser *browser;
    WebKitWebView *source_view;
    char *extension_id;
    gboolean storage_permission;
    gboolean tabs_permission;
} ExtensionBridgeContext;

static void extension_bridge_context_free(gpointer data) {
    ExtensionBridgeContext *context = data;
    if (!context) return;
    g_free(context->extension_id);
    g_free(context);
}

static void extension_bridge_context_closure_free(gpointer data, GClosure *closure) {
    (void)closure;
    extension_bridge_context_free(data);
}

static JsonObject *extension_storage_load(Browser *browser, const char *extension_id) {
    char *directory = g_build_filename(browser->data_dir, "extensions-storage", NULL);
    char *path = g_strdup_printf("%s/%s.json", directory, extension_id);
    JsonObject *object = json_object_new();
    char *contents = NULL;
    gsize length = 0;
    if (g_file_get_contents(path, &contents, &length, NULL) &&
        length <= 5 * 1024 * 1024) {
        JsonParser *parser = json_parser_new();
        if (json_parser_load_from_data(parser, contents, (gssize)length, NULL) &&
            JSON_NODE_HOLDS_OBJECT(json_parser_get_root(parser))) {
            json_object_unref(object);
            object = json_object_ref(json_node_get_object(json_parser_get_root(parser)));
        }
        g_object_unref(parser);
    }
    g_free(contents);
    g_free(path);
    g_free(directory);
    return object;
}

static gboolean extension_storage_save(Browser *browser, const char *extension_id,
                                       JsonObject *object) {
    char *directory = g_build_filename(browser->data_dir, "extensions-storage", NULL);
    char *path = g_strdup_printf("%s/%s.json", directory, extension_id);
    gboolean ok = g_mkdir_with_parents(directory, 0700) == 0;
    if (ok) g_chmod(directory, 0700);
    JsonNode *root = json_node_new(JSON_NODE_OBJECT);
    json_node_set_object(root, object);
    JsonGenerator *generator = json_generator_new();
    json_generator_set_root(generator, root);
    char *contents = json_generator_to_data(generator, NULL);
    if (ok && contents && strlen(contents) <= 5 * 1024 * 1024)
        ok = g_file_set_contents(path, contents, -1, NULL);
    else if (ok) ok = FALSE;
    if (ok) ok = g_chmod(path, 0600) == 0;
    g_free(contents);
    g_object_unref(generator);
    json_node_free(root);
    g_free(path);
    g_free(directory);
    return ok;
}

static void extension_storage_reply(JSCValue *message, WebKitScriptMessageReply *reply,
                                    const char *json) {
    JSCContext *context = jsc_value_get_context(message);
    JSCValue *result = jsc_value_new_from_json(context, json ? json : "{\"ok\":false}");
    if (result) {
        webkit_script_message_reply_return_value(reply, result);
        g_object_unref(result);
    } else {
        webkit_script_message_reply_return_error_message(reply, "Invalid extension storage response");
    }
}

static JsonObject *extension_tab_info(BrowserTab *page) {
    JsonObject *tab = json_object_new();
    json_object_set_int_member(tab, "id", page->id);
    json_object_set_string_member(tab, "url", page->state->uri);
    json_object_set_string_member(tab, "title", page->state->title ? page->state->title : "");
    json_object_set_boolean_member(tab, "active", page == current_tab(page->browser));
    json_object_set_boolean_member(tab, "pinned", page->state->pinned);
    json_object_set_boolean_member(tab, "discarded", !page->view);
    json_object_set_int_member(tab, "index", tab_position(page));
    return tab;
}

static void register_extension_bridge(Browser *browser,
                                      WebKitUserContentManager *manager,
                                      const char *extension_id,
                                      gboolean storage_permission,
                                      gboolean tabs_permission);

typedef struct {
    gint refs;
    Browser *browser;
    char *extension_id;
    GPtrArray *scripts;
    guint next_script;
    char *bootstrap;
    gboolean started;
} ExtensionBackground;

static ExtensionBackground *extension_background_ref(ExtensionBackground *background) {
    g_atomic_int_inc(&background->refs);
    return background;
}

static void extension_background_unref(gpointer data) {
    ExtensionBackground *background = data;
    if (!background || !g_atomic_int_dec_and_test(&background->refs)) return;
    g_free(background->extension_id);
    g_free(background->bootstrap);
    g_ptr_array_unref(background->scripts);
    g_free(background);
}

static void extension_background_evaluate_next(ExtensionBackground *background);

static void extension_background_script_finished(GObject *object,
                                                   GAsyncResult *result,
                                                   gpointer user_data) {
    ExtensionBackground *background = user_data;
    GError *error = NULL;
    JSCValue *value = webkit_web_view_evaluate_javascript_finish(
        WEBKIT_WEB_VIEW(object), result, &error);
    if (!value && error)
        g_warning("Extension %s background script failed: %s",
                  background->extension_id, error->message);
    if (value) g_object_unref(value);
    g_clear_error(&error);
    background->next_script++;
    extension_background_evaluate_next(background);
    extension_background_unref(background);
}

static void extension_background_evaluate_next(ExtensionBackground *background) {
    if (background->next_script >= background->scripts->len) return;
    const char *source = g_ptr_array_index(background->scripts,
                                            background->next_script);
    WebKitWebView *view = g_hash_table_lookup(background->browser->extension_backgrounds,
                                               background->extension_id);
    if (!view) return;
    webkit_web_view_evaluate_javascript(view, source, -1,
        background->extension_id, NULL, NULL,
        extension_background_script_finished,
        extension_background_ref(background));
}

static void extension_background_bootstrap_finished(GObject *object,
                                                      GAsyncResult *result,
                                                      gpointer user_data) {
    ExtensionBackground *background = user_data;
    GError *error = NULL;
    JSCValue *value = webkit_web_view_evaluate_javascript_finish(
        WEBKIT_WEB_VIEW(object), result, &error);
    if (!value && error)
        g_warning("Extension %s background runtime failed: %s",
                  background->extension_id, error->message);
    if (value) g_object_unref(value);
    g_clear_error(&error);
    extension_background_evaluate_next(background);
    extension_background_unref(background);
}

static void extension_background_load_changed(WebKitWebView *view,
                                               WebKitLoadEvent event,
                                               gpointer user_data) {
    (void)view;
    ExtensionBackground *background = user_data;
    if (event != WEBKIT_LOAD_FINISHED || background->started) return;
    background->started = TRUE;
    WebKitWebView *background_view = g_hash_table_lookup(
        background->browser->extension_backgrounds, background->extension_id);
    if (!background_view) return;
    webkit_web_view_evaluate_javascript(background_view, background->bootstrap, -1,
        background->extension_id, NULL, NULL,
        extension_background_bootstrap_finished,
        extension_background_ref(background));
}

static void ensure_extension_background(Browser *browser,
                                        WebKitWebView *view,
                                        const char *extension_id,
                                        JsonObject *manifest,
                                        const char *manifest_json,
                                        const char *extension_root,
                                        gboolean storage_permission,
                                        gboolean tabs_permission) {
    (void)view;
    if (!browser->extension_backgrounds ||
        g_hash_table_contains(browser->extension_backgrounds, extension_id) ||
        !json_object_has_member(manifest, "background")) return;
    JsonNode *background_node = json_object_get_member(manifest, "background");
    if (!JSON_NODE_HOLDS_OBJECT(background_node)) return;
    JsonObject *background_manifest = json_node_get_object(background_node);
    JsonNode *scripts_node = json_object_get_member(background_manifest, "scripts");
    if (!scripts_node || !JSON_NODE_HOLDS_ARRAY(scripts_node)) return;

    ExtensionBackground *background = g_new0(ExtensionBackground, 1);
    background->refs = 1;
    background->browser = browser;
    background->extension_id = g_strdup(extension_id);
    background->scripts = g_ptr_array_new_with_free_func(g_free);
    background->bootstrap = extension_runtime_bootstrap(extension_id, manifest_json);
    JsonArray *script_array = json_node_get_array(scripts_node);
    for (guint i = 0; i < json_array_get_length(script_array); i++) {
        JsonNode *script_node = json_array_get_element(script_array, i);
        if (!JSON_NODE_HOLDS_VALUE(script_node) ||
            json_node_get_value_type(script_node) != G_TYPE_STRING) continue;
        const char *relative_path = json_node_get_string(script_node);
        char *source = extension_load_resource(extension_root, relative_path);
        if (source) g_ptr_array_add(background->scripts, source);
    }
    if (background->scripts->len == 0) {
        extension_background_unref(background);
        return;
    }

    WebKitUserContentManager *manager = webkit_user_content_manager_new();
    WebKitWebView *background_view = WEBKIT_WEB_VIEW(g_object_new(
        WEBKIT_TYPE_WEB_VIEW,
        "user-content-manager", manager,
        "network-session", browser->network_session,
        NULL));
    g_object_ref_sink(background_view);
    g_object_set_data(G_OBJECT(manager), "browser-view", background_view);
    register_extension_bridge(browser, manager, extension_id,
                              storage_permission, tabs_permission);
    g_object_unref(manager);
    g_hash_table_insert(browser->extension_backgrounds,
                        g_strdup(extension_id), background_view);
    g_signal_connect(background_view, "load-changed",
        G_CALLBACK(extension_background_load_changed), background);
    g_object_set_data_full(G_OBJECT(background_view), "extension-background",
                           background, extension_background_unref);
    webkit_web_view_load_uri(background_view, "about:blank");
}

static gboolean extension_storage_message(WebKitUserContentManager *manager,
                                          JSCValue *message,
                                          WebKitScriptMessageReply *reply,
                                          gpointer user_data) {
    (void)manager;
    ExtensionBridgeContext *context = user_data;
    if (context->browser->closing) {
        Browser *active = active_browser(context->browser);
        if (!active || !context->source_view ||
            !g_object_get_data(G_OBJECT(context->source_view), "extension-background")) {
            extension_storage_reply(message, reply, "{\"ok\":false,\"error\":\"window-closed\"}");
            return TRUE;
        }
        context->browser = active;
    }
    char *payload = jsc_value_to_json(message, 0);
    JsonParser *parser = json_parser_new();
    if (!payload || strlen(payload) > 5 * 1024 * 1024 ||
        !json_parser_load_from_data(parser, payload, -1, NULL) ||
        !JSON_NODE_HOLDS_OBJECT(json_parser_get_root(parser))) {
        extension_storage_reply(message, reply, "{\"ok\":false,\"error\":\"invalid-message\"}");
        g_free(payload);
        g_object_unref(parser);
        return TRUE;
    }
    JsonObject *request = json_node_get_object(json_parser_get_root(parser));
    const char *operation = json_object_has_member(request, "op")
        ? json_object_get_string_member(request, "op") : "";
    JsonObject *store = extension_storage_load(context->browser, context->extension_id);
    JsonObject *changes = json_object_new();
    JsonObject *values = json_object_new();
    gboolean changed = FALSE;
    gboolean ok = TRUE;

    gboolean storage_operation = g_str_equal(operation, "get") ||
        g_str_equal(operation, "set") || g_str_equal(operation, "remove") ||
        g_str_equal(operation, "clear");
    gboolean tabs_operation = g_str_has_prefix(operation, "tabs-");
    BrowserTab *source_tab = tab_for_view(context->source_view);
    if ((tabs_operation && source_tab && !tab_in_space(source_tab)) ||
        (storage_operation && !context->storage_permission) ||
        (tabs_operation && !context->tabs_permission)) {
        extension_storage_reply(message, reply,
            "{\"ok\":false,\"error\":\"permission-not-granted\"}");
        json_object_unref(store);
        json_object_unref(changes);
        json_object_unref(values);
        g_object_unref(parser);
        g_free(payload);
        return TRUE;
    }

    if (g_str_equal(operation, "tabs-create")) {
        const char *uri = "about:blank";
        JsonNode *url_node = json_object_get_member(request, "url");
        if (url_node && JSON_NODE_HOLDS_VALUE(url_node) &&
            json_node_get_value_type(url_node) == G_TYPE_STRING)
            uri = json_node_get_string(url_node);
        gboolean active = !json_object_has_member(request, "active") ||
            json_object_get_boolean_member(request, "active");
        g_autofree char *normalised = address_resolve(uri, context->browser->search_engine, FALSE);
        if (normalised) {
            g_autoptr(SessionTab) state = session_tab_new(normalised, FALSE);
            BrowserTab *created = open_tab(context->browser, state, active);
            ensure_view(created);
            json_object_set_object_member(values, "tab", extension_tab_info(created));
        } else ok = FALSE;
    } else if (g_str_equal(operation, "tabs-update")) {
        BrowserTab *target = tab_by_id(context->browser, json_object_get_int_member(request, "tabId"));
        JsonNode *properties_node = json_object_get_member(request, "properties");
        if (target && !target->state->private_tab && properties_node && JSON_NODE_HOLDS_OBJECT(properties_node)) {
            JsonObject *properties = json_node_get_object(properties_node);
            if (json_object_has_member(properties, "url")) {
                const char *uri = json_object_get_string_member(properties, "url");
                g_autofree char *normalised = address_resolve(uri, context->browser->search_engine, FALSE);
                if (!normalised) ok = FALSE;
                else if (target->view) webkit_web_view_load_uri(target->view, normalised);
                else {
                    tab_sleep_clear(&target->sleep);
                    g_free(target->state->uri);
                    target->state->uri = g_strdup(normalised);
                    g_clear_pointer(&target->state->title, g_free);
                    refresh_tab_label(target);
                }
            }
            if (ok && json_object_has_member(properties, "active") &&
                json_object_get_boolean_member(properties, "active"))
                select_tab(target);
            json_object_set_object_member(values, "tab", extension_tab_info(target));
            save_session(context->browser);
        } else ok = FALSE;
    } else if (g_str_equal(operation, "tabs-remove")) {
        BrowserTab *target = tab_by_id(context->browser, json_object_get_int_member(request, "tabId"));
        if (target && !target->state->private_tab) close_tab(NULL, target->page);
        else ok = FALSE;
    } else if (g_str_equal(operation, "tabs-query")) {
        JsonArray *tabs = json_array_new();
        JsonObject *query = json_object_has_member(request, "queryInfo")
            ? json_object_get_object_member(request, "queryInfo") : NULL;
        gboolean has_active_filter = query && json_object_has_member(query, "active");
        gboolean active_filter = has_active_filter &&
            json_object_get_boolean_member(query, "active");
        int count = gtk_notebook_get_n_pages(GTK_NOTEBOOK(context->browser->tabs));
        for (int i = 0; i < count; i++) {
            BrowserTab *tab = tab_at(context->browser, i);
            if (!tab_in_space(tab) || tab->state->private_tab) continue;
            gboolean active = tab == current_tab(context->browser);
            if (has_active_filter && active != active_filter) continue;
            json_array_add_object_element(tabs, extension_tab_info(tab));
        }
        json_object_set_array_member(values, "tabs", tabs);
    } else if (g_str_equal(operation, "tabs-getCurrent")) {
        BrowserTab *tab = tab_for_view(context->source_view);
        if (tab && !tab->state->private_tab && tab_position(tab) >= 0)
            json_object_set_object_member(values, "tab", extension_tab_info(tab));
    } else if (g_str_equal(operation, "tabs-sendMessage") ||
               g_str_equal(operation, "runtime-sendMessage")) {
        JsonNode *message_node = json_object_get_member(request, "message");
        if (message_node) {
            JsonGenerator *message_generator = json_generator_new();
            json_generator_set_root(message_generator, message_node);
            char *message_json = json_generator_to_data(message_generator, NULL);
            int target_id = json_object_has_member(request, "tabId")
                ? json_object_get_int_member(request, "tabId") : -1;
            WebKitWebView *background_target = g_hash_table_lookup(
                context->browser->extension_backgrounds, context->extension_id);
            gboolean runtime_from_background =
                g_str_equal(operation, "runtime-sendMessage") &&
                background_target == context->source_view;
            int sender_id = context->source_view
                ? GPOINTER_TO_INT(g_object_get_data(G_OBJECT(context->source_view), "tab-id")) : -1;
            JsonObject *sender = json_object_new();
            json_object_set_int_member(sender, "id", sender_id);
            JsonNode *sender_node = json_node_new(JSON_NODE_OBJECT);
            json_node_take_object(sender_node, sender);
            JsonGenerator *sender_generator = json_generator_new();
            json_generator_set_root(sender_generator, sender_node);
            char *sender_json = json_generator_to_data(sender_generator, NULL);
            for (int i = 0; i < gtk_notebook_get_n_pages(GTK_NOTEBOOK(context->browser->tabs)); i++) {
                BrowserTab *candidate = tab_at(context->browser, i);
                if (!tab_in_space(candidate) || candidate->state->private_tab) continue;
                WebKitWebView *target = candidate->view;
                if (!target) continue;
                if (g_str_equal(operation, "runtime-sendMessage") &&
                    !runtime_from_background) continue;
                int id = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(target), "tab-id"));
                if (g_str_equal(operation, "tabs-sendMessage") && id != target_id) continue;
                char *script = g_strdup_printf(
                    "(()=>{const r=globalThis.chrome&&globalThis.chrome.runtime;"
                    "if(r&&typeof r._dispatchMessage==='function')r._dispatchMessage(%s,{tab:%s});})();",
                    message_json ? message_json : "null", sender_json ? sender_json : "{}");
                webkit_web_view_evaluate_javascript(target, script, -1,
                    context->extension_id, NULL, NULL, NULL, NULL);
                g_free(script);
            }
            if (g_str_equal(operation, "runtime-sendMessage")) {
                WebKitWebView *background_view = g_hash_table_lookup(
                    context->browser->extension_backgrounds, context->extension_id);
                if (background_view && background_view != context->source_view) {
                    char *script = g_strdup_printf(
                        "(()=>{const r=globalThis.chrome&&globalThis.chrome.runtime;"
                        "if(r&&typeof r._dispatchMessage==='function')r._dispatchMessage(%s,{tab:%s});})();",
                        message_json ? message_json : "null",
                        sender_json ? sender_json : "{}");
                    webkit_web_view_evaluate_javascript(background_view, script, -1,
                        context->extension_id, NULL, NULL, NULL, NULL);
                    g_free(script);
                }
            }
            g_free(sender_json);
            g_object_unref(sender_generator);
            json_node_free(sender_node);
            g_free(message_json);
            g_object_unref(message_generator);
        } else {
            ok = FALSE;
        }
    } else if (g_str_equal(operation, "get")) {
        JsonNode *keys = json_object_get_member(request, "keys");
        if (!keys || JSON_NODE_HOLDS_NULL(keys)) {
            GList *members = json_object_get_members(store);
            for (GList *item = members; item; item = item->next) {
                const char *key = item->data;
                json_object_set_member(values, key,
                    json_node_copy(json_object_get_member(store, key)));
            }
            g_list_free(members);
        } else if (JSON_NODE_HOLDS_VALUE(keys) &&
                   json_node_get_value_type(keys) == G_TYPE_STRING) {
            const char *key = json_node_get_string(keys);
            JsonNode *value = json_object_get_member(store, key);
            if (value) json_object_set_member(values, key, json_node_copy(value));
        } else if (JSON_NODE_HOLDS_ARRAY(keys)) {
            JsonArray *array = json_node_get_array(keys);
            for (guint i = 0; i < json_array_get_length(array); i++) {
                JsonNode *item = json_array_get_element(array, i);
                if (!JSON_NODE_HOLDS_VALUE(item) ||
                    json_node_get_value_type(item) != G_TYPE_STRING) continue;
                const char *key = json_node_get_string(item);
                JsonNode *value = json_object_get_member(store, key);
                if (value) json_object_set_member(values, key, json_node_copy(value));
            }
        } else {
            ok = FALSE;
        }
    } else if (g_str_equal(operation, "set")) {
        JsonNode *items_node = json_object_get_member(request, "items");
        if (!items_node || !JSON_NODE_HOLDS_OBJECT(items_node)) {
            ok = FALSE;
        } else {
            JsonObject *items = json_node_get_object(items_node);
            GList *members = json_object_get_members(items);
            for (GList *item = members; item; item = item->next) {
                const char *key = item->data;
                JsonNode *next = json_object_get_member(items, key);
                JsonNode *previous = json_object_get_member(store, key);
                JsonObject *change = json_object_new();
                if (previous) json_object_set_member(change, "oldValue", json_node_copy(previous));
                json_object_set_member(change, "newValue", json_node_copy(next));
                json_object_set_object_member(changes, key, change);
                json_object_set_member(store, key, json_node_copy(next));
                changed = TRUE;
            }
            g_list_free(members);
        }
    } else if (g_str_equal(operation, "remove")) {
        JsonNode *keys = json_object_get_member(request, "keys");
        if (!keys) ok = FALSE;
        else {
            GPtrArray *names = g_ptr_array_new_with_free_func(g_free);
            if (JSON_NODE_HOLDS_VALUE(keys) &&
                json_node_get_value_type(keys) == G_TYPE_STRING) {
                g_ptr_array_add(names, g_strdup(json_node_get_string(keys)));
            } else if (JSON_NODE_HOLDS_ARRAY(keys)) {
                JsonArray *array = json_node_get_array(keys);
                for (guint i = 0; i < json_array_get_length(array); i++) {
                    JsonNode *item = json_array_get_element(array, i);
                    if (JSON_NODE_HOLDS_VALUE(item) &&
                        json_node_get_value_type(item) == G_TYPE_STRING)
                        g_ptr_array_add(names, g_strdup(json_node_get_string(item)));
                }
            } else ok = FALSE;
            for (guint i = 0; ok && i < names->len; i++) {
                const char *key = g_ptr_array_index(names, i);
                JsonNode *previous = json_object_get_member(store, key);
                if (previous) {
                    JsonObject *change = json_object_new();
                    json_object_set_member(change, "oldValue", json_node_copy(previous));
                    json_object_set_object_member(changes, key, change);
                    json_object_remove_member(store, key);
                    changed = TRUE;
                }
            }
            g_ptr_array_unref(names);
        }
    } else if (g_str_equal(operation, "clear")) {
        GList *members = json_object_get_members(store);
        for (GList *item = members; item; item = item->next) {
            const char *key = item->data;
            JsonObject *change = json_object_new();
            json_object_set_member(change, "oldValue",
                                   json_node_copy(json_object_get_member(store, key)));
            json_object_set_object_member(changes, key, change);
        }
        changed = members != NULL;
        for (GList *item = members; item; item = item->next)
            json_object_remove_member(store, (const char *)item->data);
        g_list_free(members);
    } else {
        ok = FALSE;
    }

    if (ok && changed) ok = extension_storage_save(context->browser,
                                                    context->extension_id, store);
    JsonObject *response = json_object_new();
    json_object_set_boolean_member(response, "ok", ok);
    json_object_set_object_member(response, "value",
        g_str_equal(operation, "get") ? values : json_object_new());
    if (!g_str_equal(operation, "get")) json_object_unref(values);
    json_object_set_object_member(response, "changes", changes);
    JsonNode *response_root = json_node_new(JSON_NODE_OBJECT);
    json_node_take_object(response_root, response);
    JsonGenerator *generator = json_generator_new();
    json_generator_set_root(generator, response_root);
    char *response_json = json_generator_to_data(generator, NULL);
    extension_storage_reply(message, reply, response_json);
    g_free(response_json);
    g_object_unref(generator);
    json_node_free(response_root);
    json_object_unref(store);
    g_object_unref(parser);
    g_free(payload);
    return TRUE;
}

static void register_extension_bridge(Browser *browser,
                                      WebKitUserContentManager *manager,
                                      const char *extension_id,
                                      gboolean storage_permission,
                                      gboolean tabs_permission) {
    char *world_key = g_strdup_printf("extension-bridge-%s", extension_id);
    if (g_object_get_data(G_OBJECT(manager), world_key)) {
        g_free(world_key);
        return;
    }
    ExtensionBridgeContext *context = g_new0(ExtensionBridgeContext, 1);
    context->browser = browser;
    context->source_view = g_object_get_data(G_OBJECT(manager), "browser-view");
    context->extension_id = g_strdup(extension_id);
    context->storage_permission = storage_permission;
    context->tabs_permission = tabs_permission;
    char *handler_name = g_strdup_printf("searchExtensionBridge_%s", extension_id);
    char *signal_name = g_strdup_printf(
        "script-message-with-reply-received::%s", handler_name);
    gulong handler_id = g_signal_connect_data(manager, signal_name,
        G_CALLBACK(extension_storage_message), context,
        extension_bridge_context_closure_free, 0);
    if (webkit_user_content_manager_register_script_message_handler_with_reply(
            manager, handler_name, extension_id)) {
        g_object_set_data(G_OBJECT(manager), world_key, GINT_TO_POINTER(1));
    } else {
        g_warning("Could not register extension bridge for %s", extension_id);
        g_signal_handler_disconnect(manager, handler_id);
    }
    g_free(signal_name);
    g_free(handler_name);
    g_free(world_key);
}

static void apply_browser_extensions(Browser *browser,
                                     WebKitUserContentManager *manager,
                                     gboolean private_tab) {
    if (private_tab || !browser->extensions_path) return;
    GDir *directory = g_dir_open(browser->extensions_path, 0, NULL);
    if (!directory) return;
    const char *extension_id;
    while ((extension_id = g_dir_read_name(directory))) {
        if (strlen(extension_id) != 32) continue;
        gboolean enabled = g_key_file_has_key(browser->state, "extensions",
            extension_id, NULL) &&
            g_key_file_get_boolean(browser->state, "extensions", extension_id, NULL);
        if (!enabled) continue;

        char *manifest_path = g_build_filename(browser->extensions_path,
            extension_id, "manifest.json", NULL);
        JsonParser *parser = json_parser_new();
        GError *error = NULL;
        gboolean loaded = json_parser_load_from_file(parser, manifest_path, &error);
        g_clear_error(&error);
        g_free(manifest_path);
        if (!loaded) {
            g_object_unref(parser);
            continue;
        }
        JsonNode *root_node = json_parser_get_root(parser);
        if (!JSON_NODE_HOLDS_OBJECT(root_node)) {
            g_object_unref(parser);
            continue;
        }
        JsonObject *root = json_node_get_object(root_node);
        gboolean storage_permission = FALSE;
        gboolean tabs_permission = FALSE;
        if (json_object_has_member(root, "permissions")) {
            JsonNode *permissions_node = json_object_get_member(root, "permissions");
            if (JSON_NODE_HOLDS_ARRAY(permissions_node)) {
                JsonArray *permissions = json_node_get_array(permissions_node);
                for (guint p = 0; p < json_array_get_length(permissions); p++) {
                    JsonNode *permission = json_array_get_element(permissions, p);
                    if (JSON_NODE_HOLDS_VALUE(permission) &&
                        json_node_get_value_type(permission) == G_TYPE_STRING) {
                        const char *permission_name = json_node_get_string(permission);
                        if (g_strcmp0(permission_name, "storage") == 0)
                            storage_permission = TRUE;
                        else if (g_strcmp0(permission_name, "tabs") == 0)
                            tabs_permission = TRUE;
                    }
                    if (storage_permission && tabs_permission) break;
                }
            }
        }
        register_extension_bridge(browser, manager, extension_id,
                                  storage_permission, tabs_permission);
        if (!json_object_has_member(root, "content_scripts")) {
            g_object_unref(parser);
            continue;
        }
        JsonNode *scripts_node = json_object_get_member(root, "content_scripts");
        if (!JSON_NODE_HOLDS_ARRAY(scripts_node)) {
            g_object_unref(parser);
            continue;
        }
        JsonArray *scripts = json_node_get_array(scripts_node);
        char *extension_root = g_build_filename(browser->extensions_path,
            extension_id, NULL);
        JsonGenerator *background_generator = json_generator_new();
        json_generator_set_root(background_generator, root_node);
        char *background_manifest_json = json_generator_to_data(background_generator, NULL);
        ensure_extension_background(browser,
            g_object_get_data(G_OBJECT(manager), "browser-view"),
            extension_id, root, background_manifest_json, extension_root,
            storage_permission, tabs_permission);
        g_free(background_manifest_json);
        g_object_unref(background_generator);
        for (guint i = 0; i < json_array_get_length(scripts); i++) {
            JsonNode *entry_node = json_array_get_element(scripts, i);
            if (!JSON_NODE_HOLDS_OBJECT(entry_node)) continue;
            JsonObject *entry = json_node_get_object(entry_node);
            char **matches = extension_json_string_array(entry, "matches");
            char **excludes = extension_json_string_array(entry, "exclude_matches");
            if (!matches) {
                g_strfreev(excludes);
                continue;
            }
            const char *run_at = json_object_has_member(entry, "run_at")
                ? json_object_get_string_member(entry, "run_at") : "document_idle";
            if (g_strcmp0(run_at, "document_start") != 0 &&
                g_strcmp0(run_at, "document_end") != 0 &&
                g_strcmp0(run_at, "document_idle") != 0) {
                g_strfreev(matches);
                g_strfreev(excludes);
                continue;
            }
            gboolean all_frames = FALSE;
            if (json_object_has_member(entry, "all_frames")) {
                JsonNode *all_frames_node = json_object_get_member(entry, "all_frames");
                if (!JSON_NODE_HOLDS_VALUE(all_frames_node) ||
                    json_node_get_value_type(all_frames_node) != G_TYPE_BOOLEAN) {
                    g_strfreev(matches);
                    g_strfreev(excludes);
                    continue;
                }
                all_frames = json_node_get_boolean(all_frames_node);
            }
            WebKitUserContentInjectedFrames frames = all_frames
                ? WEBKIT_USER_CONTENT_INJECT_ALL_FRAMES
                : WEBKIT_USER_CONTENT_INJECT_TOP_FRAME;
            WebKitUserScriptInjectionTime timing =
                g_strcmp0(run_at, "document_start") == 0
                ? WEBKIT_USER_SCRIPT_INJECT_AT_DOCUMENT_START
                : WEBKIT_USER_SCRIPT_INJECT_AT_DOCUMENT_END;

            JsonGenerator *manifest_generator = json_generator_new();
            json_generator_set_root(manifest_generator, root_node);
            char *manifest_json = json_generator_to_data(manifest_generator, NULL);
            char *bootstrap = extension_runtime_bootstrap(extension_id, manifest_json);
            WebKitUserScript *runtime_script = webkit_user_script_new_for_world(
                bootstrap, frames, WEBKIT_USER_SCRIPT_INJECT_AT_DOCUMENT_START,
                extension_id, (const char * const *)matches,
                (const char * const *)excludes);
            webkit_user_content_manager_add_script(manager, runtime_script);
            webkit_user_script_unref(runtime_script);
            g_free(bootstrap);
            g_free(manifest_json);
            g_object_unref(manifest_generator);

            char **js_files = extension_json_string_array(entry, "js");
            for (guint j = 0; js_files && js_files[j]; j++) {
                char *source = extension_load_resource(extension_root, js_files[j]);
                if (source) {
                    WebKitUserScript *script = webkit_user_script_new_for_world(
                        source, frames, timing,
                        extension_id, (const char * const *)matches,
                        (const char * const *)excludes);
                    webkit_user_content_manager_add_script(manager, script);
                    webkit_user_script_unref(script);
                    g_free(source);
                }
            }
            char **css_files = extension_json_string_array(entry, "css");
            for (guint j = 0; css_files && css_files[j]; j++) {
                char *source = extension_load_resource(extension_root, css_files[j]);
                if (source) {
                    WebKitUserStyleSheet *style = webkit_user_style_sheet_new_for_world(
                        source, frames,
                        WEBKIT_USER_STYLE_LEVEL_AUTHOR, extension_id,
                        (const char * const *)matches, (const char * const *)excludes);
                    webkit_user_content_manager_add_style_sheet(manager, style);
                    webkit_user_style_sheet_unref(style);
                    g_free(source);
                }
            }
            g_strfreev(matches);
            g_strfreev(excludes);
            g_strfreev(js_files);
            g_strfreev(css_files);
        }
        g_free(extension_root);
        g_object_unref(parser);
    }
    g_dir_close(directory);
}

static void update_tab_icon(WebKitWebView *view, GParamSpec *pspec, Browser *browser) {
    (void)pspec;
    BrowserTab *tab = tab_for_view(view);
    if (!tab || browser->closing) return;
    GdkPaintable *icon = GDK_PAINTABLE(webkit_web_view_get_favicon(view));
    gboolean playing = webkit_web_view_is_playing_audio(view);
    if (playing || g_object_get_data(G_OBJECT(tab->page), "playing"))
        tab->sleep.last_heard = g_get_monotonic_time();
    if (!tab->preview_parked) tab->muted = webkit_web_view_get_is_muted(view);
    tab_sidebar_update_icon(tab->page, icon, playing, tab->muted);
    if (tab->muted || playing)
        gtk_image_set_from_icon_name(GTK_IMAGE(tab->icon), tab->muted
            ? "audio-volume-muted-symbolic" : "audio-volume-high-symbolic");
    else
        gtk_image_set_from_paintable(GTK_IMAGE(tab->icon), icon);
    gtk_widget_set_visible(tab->icon, icon || playing || tab->muted);
}

static void pane_focused(GtkEventControllerFocus *focus, Browser *browser) {
    if (browser->split.changing || browser->closing) return;
    GtkWidget *view = gtk_event_controller_get_widget(GTK_EVENT_CONTROLLER(focus));
    if (split_view_contains(&browser->split, view) && view != GTK_WIDGET(current_view(browser))) {
        BrowserTab *tab = tab_for_view(WEBKIT_WEB_VIEW(view));
        if (tab) select_tab(tab);
    }
}

static WebKitNetworkSession *network_for_space(Browser *browser, const Space *space) {
    if (space->shared) return browser->network_session;
    WebKitNetworkSession *session = g_hash_table_lookup(browser->space_sessions, space->id);
    if (session) return session;

    g_autofree char *data = g_build_filename(browser->data_dir, "spaces", space->id, "webkit", NULL);
    g_autofree char *cache = g_build_filename(g_get_user_cache_dir(), "search-linux", "profiles",
        browser->profile_name, "spaces", space->id, "webkit", NULL);
    /* Even if a folder stops being writable, never fall back to Personal. */
    g_mkdir_with_parents(data, 0700);
    g_mkdir_with_parents(cache, 0700);
    session = webkit_network_session_new(data, cache);
    webkit_website_data_manager_set_favicons_enabled(
        webkit_network_session_get_website_data_manager(session), TRUE);
    g_signal_connect(session, "download-started", G_CALLBACK(download_started), browser->profile);
    g_hash_table_insert(browser->space_sessions, g_strdup(space->id), session);
    return session;
}

/* Clear only the WebKit store of a removed, isolated UUID. The marker
 * survives a crash. A failed cleanup gets one retry on each later launch. */
static void clear_next_store(Browser *profile);

static void store_cleared(GObject *source, GAsyncResult *result, gpointer data) {
    Browser *profile = data;
    g_autofree char *id = g_queue_pop_head(&profile->pending_cleanup);
    g_autoptr(GError) error = NULL;
    Browser *active = active_browser(profile);
    if (webkit_website_data_manager_clear_finish(WEBKIT_WEBSITE_DATA_MANAGER(source), result, &error)) {
        g_key_file_remove_key(profile->state, "space-cleanup", id, NULL);
        if (active) save_session(active);
        else g_key_file_save_to_file(profile->state, profile->state_path, NULL);
    } else if (active) {
        gtk_label_set_text(GTK_LABEL(active->status), "Could not clear website data. Search will retry next launch.");
    }
    g_hash_table_remove(profile->space_sessions, id);
    if (g_queue_is_empty(&profile->pending_cleanup)) g_application_release(G_APPLICATION(profile->app));
    else clear_next_store(profile);
}

static void clear_next_store(Browser *profile) {
    Space removed = {.id = g_queue_peek_head(&profile->pending_cleanup)};
    WebKitNetworkSession *session = network_for_space(profile, &removed);
    WebKitWebsiteDataManager *manager = webkit_network_session_get_website_data_manager(session);
    WebKitFaviconDatabase *icons = webkit_website_data_manager_get_favicon_database(manager);
    if (icons) webkit_favicon_database_clear(icons);
    webkit_website_data_manager_clear(manager, WEBKIT_WEBSITE_DATA_ALL, 0, NULL, store_cleared, profile);
}

static void queue_space_cleanup(Browser *profile) {
    g_auto(GStrv) ids = g_key_file_get_keys(profile->state, "space-cleanup", NULL, NULL);
    gboolean idle = g_queue_is_empty(&profile->pending_cleanup);
    for (int i = 0; ids && ids[i]; i++) {
        const char *id = ids[i];
        if (!g_uuid_string_is_valid(id) || spaces_find(profile->spaces, id) ||
            !g_key_file_get_boolean(profile->state, "space-cleanup", id, NULL) ||
            g_hash_table_contains(profile->attempted_cleanup, id)) continue;
        g_hash_table_add(profile->attempted_cleanup, g_strdup(id));
        g_queue_push_tail(&profile->pending_cleanup, g_strdup(id));
    }
    if (idle && !g_queue_is_empty(&profile->pending_cleanup)) {
        g_application_hold(G_APPLICATION(profile->app));
        clear_next_store(profile);
    }
}

static void ensure_view(BrowserTab *tab) {
    if (tab && !tab->view) create_view(tab, NULL);
}

static void create_view(BrowserTab *tab, WebKitWebView *related) {
    Browser *browser = tab->browser;
    gboolean private_tab = tab->state->private_tab;
    g_autoptr(WebKitNetworkSession) ephemeral = NULL;
    WebKitWebView *view;
    if (related) {
        g_autoptr(WebKitUserContentManager) scripts = webkit_user_content_manager_new();
        g_autoptr(WebKitSettings) settings = webkit_settings_new();
        view = g_object_new(WEBKIT_TYPE_WEB_VIEW, "related-view", related,
                            "user-content-manager", scripts, "settings", settings, NULL);
        gtk_widget_set_visible(GTK_WIDGET(view), FALSE);
    } else {
        if (private_tab) {
            ephemeral = webkit_network_session_new_ephemeral();
            g_signal_connect(ephemeral, "download-started", G_CALLBACK(download_started), browser->profile);
        }
        view = g_object_new(WEBKIT_TYPE_WEB_VIEW, "network-session",
            private_tab ? ephemeral : network_for_space(browser,
                spaces_find(browser->spaces, tab->state->space_id)), NULL);
    }
    tab->view = view;
    g_object_add_weak_pointer(G_OBJECT(view), (gpointer *)&tab->view);
    tab->sleep.last_active = g_get_monotonic_time();
    g_object_set_data(G_OBJECT(tab->page), "sleeping", NULL);
    if (!private_tab) tab_sleep_watch(view);
    g_object_set_data(G_OBJECT(view), "browser", browser);
    g_object_set_data(G_OBJECT(view), "browser-tab", tab);
    g_object_set_data(G_OBJECT(view), "private-tab", GINT_TO_POINTER(private_tab));
    g_object_set_data(G_OBJECT(view), "tab-id", GINT_TO_POINTER(tab->id));
    WebKitUserContentManager *manager = webkit_web_view_get_user_content_manager(view);
    g_object_set_data(G_OBJECT(manager), "browser-view", view);
    g_object_set_data(G_OBJECT(tab->page), "content-manager", manager);
    apply_site_options(tab, TRUE);
    update_view_preferences(browser, view);
    links_attach(view, open_link);
    apply_user_scripts(browser, manager, private_tab);
    apply_browser_extensions(browser, manager, private_tab);
    gtk_widget_set_hexpand(GTK_WIDGET(view), TRUE);
    gtk_widget_set_vexpand(GTK_WIDGET(view), TRUE);
    GtkEventController *focus = gtk_event_controller_focus_new();
    g_signal_connect(focus, "enter", G_CALLBACK(pane_focused), browser);
    gtk_widget_add_controller(GTK_WIDGET(view), focus);
    gtk_stack_add_child(tab->preview_parent ? browser->preview.stack : browser->split.stack, GTK_WIDGET(view));
    g_signal_connect(view, "notify::favicon", G_CALLBACK(update_tab_icon), browser);
    g_signal_connect(view, "notify::is-playing-audio", G_CALLBACK(update_tab_icon), browser);
    g_signal_connect(view, "notify::is-muted", G_CALLBACK(update_tab_icon), browser);
    if (tab->muted) webkit_web_view_set_is_muted(view, TRUE);
    g_signal_connect(view, "notify::uri", G_CALLBACK(update_address), browser);
    g_signal_connect(view, "notify::title", G_CALLBACK(update_title), browser);
    g_signal_connect(view, "load-changed", G_CALLBACK(page_load_changed), browser);
    g_signal_connect(view, "decide-policy", G_CALLBACK(handle_pdf_response), browser);
    g_signal_connect(view, "permission-request", G_CALLBACK(permission_request), browser);
    g_signal_connect(view, "create", G_CALLBACK(create_popup), browser);
    if (related) return;
    tab->waiting_for_filter = !browser->profile->filters_prepared && address_is_web(tab->state->uri)
        && !tab->filters_off;
    if (!tab->waiting_for_filter && !tab_sleep_restore(view, &tab->sleep))
        webkit_web_view_load_uri(view, tab->state->uri);
    refresh_tab_label(tab);
}

static BrowserTab *open_tab(Browser *browser, const SessionTab *state, gboolean active) {
    return open_tab_shell(browser, state, active, 0);
}

static BrowserTab *open_tab_shell(Browser *browser, const SessionTab *state, gboolean active, int parent) {
    BrowserTab *tab = g_new0(BrowserTab, 1);
    tab->preview_parent = parent;
    tab->browser = browser;
    tab->state = session_tab_copy(state);
    if (state->private_tab) tab->private_settings = g_key_file_new();
    if (!tab->state->space_id) tab->state->space_id = g_strdup(browser->spaces->active->id);
    browser->selection_count = MAX(browser->selection_count, tab->state->last_used);
    tab->id = ++browser->profile->next_tab_id;
    tab->page = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    g_object_set_data_full(G_OBJECT(tab->page), "browser-tab", tab, free_tab);
    GtkWidget *tab_box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 5);
    tab->title = gtk_label_new("");
    gtk_widget_set_size_request(tab->title, 90, -1);
    gtk_label_set_max_width_chars(GTK_LABEL(tab->title), 24);
    gtk_label_set_ellipsize(GTK_LABEL(tab->title), PANGO_ELLIPSIZE_END);
    tab->pin = gtk_button_new_from_icon_name("view-pin-symbolic");
    gtk_widget_add_css_class(tab->pin, "flat");
    gtk_widget_set_focusable(tab->pin, FALSE);
    gtk_widget_set_tooltip_text(tab->pin, "Pin tab");
    GtkWidget *close = gtk_button_new_from_icon_name("window-close-symbolic");
    gtk_widget_add_css_class(close, "flat");
    gtk_widget_set_focusable(close, FALSE);
    gtk_widget_set_tooltip_text(close, "Close tab");
    tab->icon = gtk_image_new();
    gtk_image_set_pixel_size(GTK_IMAGE(tab->icon), 16);
    gtk_widget_set_visible(tab->icon, FALSE);
    gtk_box_append(GTK_BOX(tab_box), tab->icon);
    gtk_box_append(GTK_BOX(tab_box), tab->title);
    gtk_box_append(GTK_BOX(tab_box), tab->pin);
    gtk_box_append(GTK_BOX(tab_box), close);
    g_object_set_data(G_OBJECT(tab->page), "tab-title", tab->title);
    g_object_set_data(G_OBJECT(tab->page), "private-tab", GINT_TO_POINTER(state->private_tab));
    g_object_set_data(G_OBJECT(tab->page), "keep-awake", GINT_TO_POINTER(state->keep_awake));
    tab_actions_attach(tab_box, tab->page, &tab_actions, FALSE);
    g_signal_connect_object(close, "clicked", G_CALLBACK(close_tab), tab->page, 0);
    g_signal_connect_object(tab->pin, "clicked", G_CALLBACK(toggle_pin_tab), tab->page, 0);
    refresh_tab_label(tab);
    GtkNotebook *tabs = GTK_NOTEBOOK(browser->tabs);
    gtk_widget_set_visible(tab->page, tab_in_space(tab));
    gtk_notebook_append_page(tabs, tab->page, tab_box);
    gtk_notebook_set_tab_reorderable(tabs, tab->page, TRUE);
    if (state->pinned) set_tab_pinned(tab, TRUE);
    else if (!browser->restoring && !parent) tab_sidebar_append(&browser->sidebar, tab->page);
    if (active) select_tab(tab);
    save_session(browser);
    return tab;
}

static void add_tab_full(Browser *browser, const char *uri, gboolean private_tab) {
    g_autoptr(SessionTab) state = session_tab_new(uri, private_tab);
    open_tab(browser, state, TRUE);
}

static void go_home(GtkButton *button, Browser *browser) {
    (void)button;
    if (browser->homepage && *browser->homepage)
        navigate(browser, browser->homepage);
    else
        gtk_label_set_text(GTK_LABEL(browser->status),
                           "Set a homepage in Browser settings first");
}

static void new_tab(GtkButton *button, Browser *browser) {
    (void)button;
    const char *uri = browser->use_homepage_new_tabs &&
        browser->homepage && *browser->homepage
        ? browser->homepage : "about:blank";
    add_tab(browser, uri);
    if (!gtk_widget_get_visible(browser->home.root)) edit_address(NULL, browser);
}

static void new_private_tab(GtkButton *button, Browser *browser) {
    (void)button;
    add_tab_full(browser, "about:blank", TRUE);
    if (!gtk_widget_get_visible(browser->home.root)) edit_address(NULL, browser);
    gtk_label_set_text(GTK_LABEL(browser->status),
                       "Private tab — history and session data are not saved");
}

static void switch_tab(GtkNotebook *notebook, GtkWidget *page,
                       guint page_num, Browser *browser) {
    (void)notebook;
    (void)page_num;
    if (browser->restoring || browser->closing) return;
    BrowserTab *tab = tab_for_page(page);
    if (!tab_in_space(tab)) return;
    gtk_menu_button_popdown(GTK_MENU_BUTTON(browser->card.button));
    ensure_view(tab);
    BrowserTab *previous = tab_for_page(browser->foreground_page);
    if (previous) {
        curtain_cancel(previous->view);
        previous->sleep.last_active = g_get_monotonic_time();
        g_object_remove_weak_pointer(G_OBJECT(previous->page), (gpointer *)&browser->foreground_page);
    }
    browser->foreground_page = page;
    g_object_add_weak_pointer(G_OBJECT(page), (gpointer *)&browser->foreground_page);
    tab->sleep.last_active = g_get_monotonic_time();
    tab->state->last_used = ++browser->selection_count;
    split_view_present(&browser->split, GTK_WIDGET(tab->view));
    show_address(browser, tab->state->uri);
    if (omnibox_visible(&browser->omnibox)) omnibox_hide(&browser->omnibox);
    gtk_label_set_text(GTK_LABEL(browser->status), "");
    refresh_tab_label(tab);
    tab_sidebar_select(&browser->sidebar, page);
    update_home(browser, TRUE);
    gtk_widget_grab_focus(gtk_widget_get_visible(browser->home.root)
        ? browser->home.field : GTK_WIDGET(tab->view));
    follow_preview(browser);
    save_session(browser);
}

/* Both closing and sleeping detach the view. A late WebKit callback must
 * not reach a destroyed tab or mistake a replacement view for the old one. */
static void detach_view(BrowserTab *tab) {
    Browser *browser = tab->browser;
    WebKitWebView *view = tab->view;
    curtain_cancel(view);
    g_signal_handlers_disconnect_by_data(view, browser);
    g_object_set_data(G_OBJECT(view), "browser-tab", NULL);
    g_object_set_data(G_OBJECT(tab->page), "content-manager", NULL);
    g_object_remove_weak_pointer(G_OBJECT(view), (gpointer *)&tab->view);
    tab->view = NULL;
    tab->waiting_for_filter = FALSE;
    if (tab->preview_parent) {
        gtk_stack_remove(browser->preview.stack, GTK_WIDGET(view));
        return;
    }
    split_view_remove(&browser->split, GTK_WIDGET(view));
    split_view_present(&browser->split, GTK_WIDGET(current_view(browser)));
}

static void tabs_changed(GtkNotebook *notebook, GtkWidget *page,
                         guint index, Browser *browser) {
    (void)index;
    if (gtk_notebook_page_num(notebook, page) < 0) {
        BrowserTab *tab = tab_for_page(page);
        if (tab && tab->state->private_tab) downloads_forget_private(&browser->profile->downloads, tab->id);
        if (tab && tab->view) detach_view(tab);
        g_object_set_data(G_OBJECT(page), "sidebar-button", NULL);
    }
    if (browser->restoring || browser->closing) return;
    update_home(browser, FALSE);
    tab_sidebar_refresh(&browser->sidebar);
    save_session(browser);
}

static void find_update(GtkEditable *editable, Browser *browser) {
    (void)editable;
    WebKitWebView *view = front_view(browser);
    if (!view) return;
    const char *query = gtk_editable_get_text(GTK_EDITABLE(browser->find_entry));
    WebKitFindController *controller = webkit_web_view_get_find_controller(view);
    if (query && *query)
        webkit_find_controller_search(controller, query,
            WEBKIT_FIND_OPTIONS_CASE_INSENSITIVE | WEBKIT_FIND_OPTIONS_WRAP_AROUND,
            G_MAXUINT);
    else
        webkit_find_controller_search_finish(controller);
}

static void find_next_clicked(GtkButton *button, Browser *browser) {
    (void)button;
    WebKitWebView *view = front_view(browser);
    if (view) webkit_find_controller_search_next(
        webkit_web_view_get_find_controller(view));
}

static void find_previous_clicked(GtkButton *button, Browser *browser) {
    (void)button;
    WebKitWebView *view = front_view(browser);
    if (view) webkit_find_controller_search_previous(
        webkit_web_view_get_find_controller(view));
}

static void find_close_clicked(GtkButton *button, Browser *browser) {
    (void)button;
    WebKitWebView *view = front_view(browser);
    if (view) webkit_find_controller_search_finish(
        webkit_web_view_get_find_controller(view));
    gtk_widget_set_visible(browser->find_bar, FALSE);
    gtk_widget_grab_focus(GTK_WIDGET(front_view(browser)));
}


typedef struct {
    GWeakRef page;
    guint64 selection;
} PasteRequest;

static void pasted(GObject *source, GAsyncResult *result, gpointer data) {
    PasteRequest *request = data;
    g_autofree char *text = gdk_clipboard_read_text_finish(GDK_CLIPBOARD(source), result, NULL);
    g_autoptr(GtkWidget) page = g_weak_ref_get(&request->page);
    guint64 selection = request->selection;
    g_weak_ref_clear(&request->page);
    g_free(request);
    if (!page || !gtk_widget_get_root(page)) return;
    BrowserTab *tab = tab_for_page(page);
    if (!tab || tab->browser->closing || tab != front_tab(tab->browser) ||
        selection != tab->browser->selection_count) return;
    Browser *browser = tab->browser;
    if (!text || !*g_strstrip(text)) {
        gtk_label_set_text(GTK_LABEL(browser->status), "Clipboard contains no text");
        return;
    }
    if (omnibox_visible(&browser->omnibox)) omnibox_hide(&browser->omnibox);
    navigate(browser, text);
    gtk_widget_grab_focus(GTK_WIDGET(tab->view));
}

static void paste_and_go(GtkButton *button, Browser *browser) {
    (void)button;
    BrowserTab *tab = front_tab(browser);
    if (!tab) return;
    PasteRequest *request = g_new0(PasteRequest, 1);
    g_weak_ref_init(&request->page, tab->page);
    request->selection = browser->selection_count;
    gdk_clipboard_read_text_async(gtk_widget_get_clipboard(browser->window), NULL, pasted, request);
}

static void pin_current(GtkButton *button, Browser *browser);
static void set_layout(Browser *browser, gboolean top);
static void toggle_layout(GtkButton *button, Browser *browser);
static void toggle_sidebar(GtkButton *button, Browser *browser);
static void show_browser_settings(GtkButton *button, Browser *browser);
static void request_pip(GtkButton *button, Browser *browser);
static void split_toggle(GtkButton *button, Browser *browser);
static void split_add(GtkButton *button, Browser *browser);
static void open_site_card(Browser *browser);
static void print_page(Browser *browser);

static void key_released(GtkEventControllerKey *controller, guint keyval,
                         guint keycode, GdkModifierType state, Browser *browser) {
    (void)controller;
    (void)keycode;
    (void)state;
    omnibox_release(&browser->omnibox, keyval);
}

/* Changing visibility may synchronously select several notebook pages.
 * Only the final selection should load, take focus and enter recent history. */
static void present_space(Browser *browser, BrowserTab *preferred) {
    GtkNotebook *tabs = GTK_NOTEBOOK(browser->tabs);
    browser->restoring = TRUE;
    BrowserTab *selected = NULL;
    int count = gtk_notebook_get_n_pages(tabs);
    for (int i = 0; i < count; i++) {
        BrowserTab *tab = tab_at(browser, i);
        gboolean show = tab_in_space(tab);
        gtk_widget_set_visible(tab->page, show);
        if (show && (!selected || tab->state->last_used > selected->state->last_used))
            selected = tab;
    }
    if (tab_in_space(preferred)) selected = preferred;
    if (!selected) {
        g_autoptr(SessionTab) blank = session_tab_new(NULL, FALSE);
        selected = open_tab(browser, blank, FALSE);
    }
    select_tab(selected);
    browser->restoring = FALSE;
    tab_sidebar_refresh(&browser->sidebar);
    space_panel_update(&browser->space_panel);
    switch_tab(tabs, selected->page, tab_position(selected), browser);
}

static void remove_space_tabs(Browser *browser, Space *space, Space *fallback) {
    if (browser->spaces->active == space) {
        browser->spaces->active = fallback;
        if (!browser->closing) present_space(browser, NULL);
    }
    if (browser->closing) return;
    browser->restoring = TRUE;
    GtkNotebook *tabs = GTK_NOTEBOOK(browser->tabs);
    for (int i = gtk_notebook_get_n_pages(tabs) - 1; i >= 0; i--) {
        BrowserTab *tab = tab_at(browser, i);
        if (!g_strcmp0(tab->state->space_id, space->id)) gtk_notebook_remove_page(tabs, i);
    }
    browser->restoring = FALSE;
    for (GList *item = browser->closed_tabs.head; item; ) {
        GList *next = item->next;
        SessionTab *tab = item->data;
        if (!g_strcmp0(tab->space_id, space->id)) {
            g_queue_delete_link(&browser->closed_tabs, item);
            session_tab_free(tab);
        }
        item = next;
    }
}

static gboolean remove_space(gpointer data, Space *space, GError **error) {
    Browser *browser = data;
    Browser *profile = browser->profile;
    Space *fallback = spaces_after_removal(browser->spaces, space);
    if (!fallback || browser->closing) {
        g_set_error_literal(error, G_FILE_ERROR, G_FILE_ERROR_INVAL, "Keep at least one space.");
        return FALSE;
    }
    if (!downloads_forget_space(&profile->downloads, space->id)) {
        g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_BUSY,
                            "Wait for downloads in this space to finish or cancel them first.");
        return FALSE;
    }
    for (guint i = 0; i < profile->windows->len; i++)
        remove_space_tabs(g_ptr_array_index(profile->windows, i), space, fallback);
    spaces_remove(browser->spaces, space, profile->state);
    for (guint i = 0; i < profile->windows->len; i++) {
        Browser *other = g_ptr_array_index(profile->windows, i);
        if (!other->closing) space_panel_update(&other->space_panel);
    }
    g_clear_handle_id(&profile->save_timeout, g_source_remove);
    flush_session(profile);
    return TRUE;
}

static void switch_space(gpointer data, Space *space) {
    Browser *browser = data;
    GPtrArray *windows = browser->profile->windows;
    for (guint i = 0; i < windows->len; i++) {
        Browser *other = g_ptr_array_index(windows, i);
        if (other != browser && !other->closing) space_panel_update(&other->space_panel);
    }
    if (space != browser->spaces->active) {
        browser->spaces->active = space;
        present_space(browser, NULL);
    } else {
        space_panel_update(&browser->space_panel);
        save_session(browser);
    }
}

static void jump_relative(Browser *browser, int offset) {
    GtkNotebook *tabs = GTK_NOTEBOOK(browser->tabs);
    int count = gtk_notebook_get_n_pages(tabs);
    int current = gtk_notebook_get_current_page(tabs);
    for (int step = 1; step < count; step++) {
        BrowserTab *tab = tab_at(browser, (current + count + offset * step) % count);
        if (!tab_in_space(tab)) continue;
        select_tab(tab);
        break;
    }
}

static gboolean key_pressed(GtkEventControllerKey *controller, guint keyval,
                            guint keycode, GdkModifierType state, Browser *browser) {
    (void)controller;
    (void)keycode;
    GdkModifierType mods = state & gtk_accelerator_get_default_mod_mask();
    guint key = gdk_keyval_to_lower(keyval);
    WebKitWebView *view = current_view(browser);
    if (key == GDK_KEY_Escape && curtain_cancel(front_view(browser))) {
        gtk_label_set_text(GTK_LABEL(browser->status), "");
        return TRUE;
    }
    if (omnibox_key(&browser->omnibox, keyval, mods)) return TRUE;
    BrowserCommand command = shortcut_command(&browser->shortcuts, keyval, state);
    BrowserTab *tab = current_tab(browser);
    WebKitWebView *peek = link_preview_view(&browser->preview);
    if (peek && !omnibox_visible(&browser->omnibox)) {
        if (key == GDK_KEY_Escape || command == CMD_CLOSE_TAB) {
            preview_action(browser, FALSE);
            return TRUE;
        }
        if ((key == GDK_KEY_Return || key == GDK_KEY_KP_Enter) && mods == GDK_CONTROL_MASK) {
            preview_action(browser, TRUE);
            return TRUE;
        }
        if (command == CMD_COPY_ADDRESS) {
            const char *url = webkit_web_view_get_uri(peek);
            if (url) gdk_clipboard_set_text(gtk_widget_get_clipboard(browser->window), url);
            return TRUE;
        }
        view = peek;
    }
    switch (command) {
    case CMD_ADDRESS: edit_address(NULL, browser); return TRUE;
    case CMD_SEARCH_TABS: search_tabs(NULL, browser); return TRUE;
    case CMD_NEW_TAB: new_tab(NULL, browser); return TRUE;
    case CMD_NEW_WINDOW: new_window(NULL, browser); return TRUE;
    case CMD_QUIT: quit_browser(NULL, browser); return TRUE;
    case CMD_CLOSE_TAB: if (tab) close_tab(NULL, tab->page); return TRUE;
    case CMD_PASTE_GO: paste_and_go(NULL, browser); return TRUE;
    case CMD_PRIVATE: new_private_tab(NULL, browser); return TRUE;
    default: break;
    }
    if (omnibox_visible(&browser->omnibox)) return FALSE;
    if (key == GDK_KEY_Escape && gtk_widget_get_visible(browser->find_bar)) {
        find_close_clicked(NULL, browser);
        return TRUE;
    }
    /* Fixed alternatives keep common Linux editing/navigation keys available. */
    if (key == GDK_KEY_F5 && !mods) command = CMD_RELOAD;
    if (mods == GDK_CONTROL_MASK) {
        if (key == GDK_KEY_bracketleft) command = CMD_BACK;
        if (key == GDK_KEY_bracketright) command = CMD_FORWARD;
        if (key == GDK_KEY_Page_Up) command = CMD_PREVIOUS;
        if (key == GDK_KEY_Page_Down) command = CMD_NEXT;
    }
    switch (command) {
    case CMD_FIND_NEXT:
    case CMD_FIND_PREVIOUS:
        if (gtk_widget_get_visible(browser->find_bar)) {
            if (command == CMD_FIND_NEXT) find_next_clicked(NULL, browser);
            else find_previous_clicked(NULL, browser);
            return TRUE;
        }
        G_GNUC_FALLTHROUGH;
    case CMD_FIND:
        gtk_widget_set_visible(browser->find_bar, TRUE);
        gtk_widget_grab_focus(browser->find_entry);
        gtk_editable_select_region(GTK_EDITABLE(browser->find_entry), 0, -1);
        return TRUE;
    case CMD_RELOAD: if (view) webkit_web_view_reload(view); return TRUE;
    case CMD_RELOAD_FRESH: if (view) webkit_web_view_reload_bypass_cache(view); return TRUE;
    case CMD_HOME: go_home(NULL, browser); return TRUE;
    case CMD_REOPEN: reopen_tab(NULL, browser); return TRUE;
    case CMD_BOOKMARK: add_bookmark(NULL, browser); return TRUE;
    case CMD_BOOKMARKS: show_bookmarks(NULL, browser); return TRUE;
    case CMD_LAYOUT: toggle_layout(NULL, browser); return TRUE;
    case CMD_READER: open_reader(NULL, browser); return TRUE;
    case CMD_PIP: request_pip(NULL, browser); return TRUE;
    case CMD_HIDE_ELEMENT: show_element_hider(NULL, browser); return TRUE;
    case CMD_HIDDEN: show_hidden_elements(NULL, browser); return TRUE;
    case CMD_DOWNLOADS: show_downloads(NULL, browser); return TRUE;
    case CMD_PREVIOUS: jump_relative(browser, -1); return TRUE;
    case CMD_NEXT: jump_relative(browser, 1); return TRUE;
    case CMD_COPY_ADDRESS:
        if (tab) gdk_clipboard_set_text(gtk_widget_get_clipboard(browser->window), tab->state->uri);
        return TRUE;
    case CMD_CLOSE_WINDOW: gtk_window_close(GTK_WINDOW(browser->window)); return TRUE;
    case CMD_FULLSCREEN:
        if (gtk_window_is_fullscreen(GTK_WINDOW(browser->window)))
            gtk_window_unfullscreen(GTK_WINDOW(browser->window));
        else gtk_window_fullscreen(GTK_WINDOW(browser->window));
        return TRUE;
    case CMD_SPLIT: split_toggle(NULL, browser); return TRUE;
    case CMD_SPLIT_ADD: split_add(NULL, browser); return TRUE;
    case CMD_PANE_LEFT: case CMD_PANE_RIGHT: {
        GtkWidget *neighbor = split_view_adjacent(&browser->split, GTK_WIDGET(view),
                                                   command == CMD_PANE_LEFT ? -1 : 1);
        if (neighbor) select_tab(tab_for_view(WEBKIT_WEB_VIEW(neighbor)));
        return TRUE;
    }
    case CMD_PASSWORDS: show_password_manager(NULL, browser); return TRUE;
    case CMD_BACK: go_back(NULL, browser); return TRUE;
    case CMD_FORWARD: go_forward(NULL, browser); return TRUE;
    case CMD_DUPLICATE: duplicate_tab(NULL, browser); return TRUE;
    case CMD_PIN: pin_current(NULL, browser); return TRUE;
    case CMD_MUTE: if (tab) tab_actions.action(tab->page, TAB_MUTE); return TRUE;
    case CMD_SITE: open_site_card(browser); return TRUE;
    case CMD_PRINT: print_page(browser); return TRUE;
    case CMD_SIDEBAR: toggle_sidebar(NULL, browser); return TRUE;
    case CMD_HISTORY: show_history(NULL, browser); return TRUE;
    case CMD_SETTINGS: show_browser_settings(NULL, browser); return TRUE;
    default: break;
    }
    if (key >= GDK_KEY_1 && key <= GDK_KEY_9) {
        guint i = key - GDK_KEY_1;
        if (mods == (GDK_CONTROL_MASK | GDK_ALT_MASK)) {
            if (i >= browser->spaces->items->len) return FALSE;
            switch_space(browser, g_ptr_array_index(browser->spaces->items, i));
            return TRUE;
        }
        if (mods == GDK_CONTROL_MASK) {
            select_tab(visible_tab(browser, key == GDK_KEY_9 ? -1 : (int)i));
            return TRUE;
        }
    }
    if ((mods == GDK_CONTROL_MASK || mods == (GDK_CONTROL_MASK | GDK_SHIFT_MASK)) && view) {
        double level = webkit_web_view_get_zoom_level(view);
        switch (key) {
        case GDK_KEY_plus: case GDK_KEY_equal: case GDK_KEY_KP_Add: level += 0.1; break;
        case GDK_KEY_minus: case GDK_KEY_KP_Subtract: level -= 0.1; break;
        case GDK_KEY_0: case GDK_KEY_KP_0: level = 1.0; break;
        default: return FALSE;
        }
        webkit_web_view_set_zoom_level(view, CLAMP(level, 0.3, 3.0));
        save_site_zoom(browser, view);
        return TRUE;
    }
    return FALSE;
}

static gboolean hide_status(gpointer data) {
    Browser *browser = data;
    browser->status_timeout = 0;
    gtk_label_set_text(GTK_LABEL(browser->status), "");
    return G_SOURCE_REMOVE;
}

static void status_changed(GtkLabel *label, GParamSpec *pspec, Browser *browser) {
    (void)pspec;
    g_clear_handle_id(&browser->status_timeout, g_source_remove);
    if (!*gtk_label_get_text(label)) {
        gtk_widget_set_visible(GTK_WIDGET(label), FALSE);
        return;
    }
    gtk_widget_set_visible(GTK_WIDGET(label), TRUE);
    browser->status_timeout = g_timeout_add_seconds(6, hide_status, browser);
}

static gboolean window_close(GtkWindow *window, Browser *browser) {
    (void)window;
    if (browser->closing) return FALSE;
    Browser *profile = browser->profile;
    g_clear_handle_id(&profile->save_timeout, g_source_remove);
    /* A closed window drops out of the session. Closing the last one keeps
     * it for next launch. Quit saves all windows before any are closed. */
    browser->closing = TRUE;
    if (!profile->quitting) {
        gboolean last = !active_browser(profile);
        if (last) browser->closing = FALSE;
        flush_session(profile);
        browser->closing = TRUE;
    }
    if (profile->downloads_owner == browser) {
        downloads_close(&profile->downloads);
        profile->downloads_owner = NULL;
    }
    int count = gtk_notebook_get_n_pages(GTK_NOTEBOOK(browser->tabs));
    for (int i = 0; i < count; i++) {
        BrowserTab *tab = tab_at(browser, i);
        if (tab->state->private_tab) downloads_forget_private(&profile->downloads, tab->id);
    }
    curtain_cancel(front_view(browser));
    g_clear_handle_id(&browser->sleep_timeout, g_source_remove);
    omnibox_hide(&browser->omnibox);
    engine_suggest_clear(&browser->omnibox.provider);
    home_page_clear(&browser->home);
    g_queue_clear_full(&browser->closed_tabs, session_tab_free);
    g_clear_handle_id(&browser->status_timeout, g_source_remove);
    g_signal_handlers_disconnect_by_data(browser->tabs, browser);
    return FALSE;
}

static void quit_browser(GtkButton *button, Browser *browser) {
    (void)button;
    Browser *profile = browser->profile;
    if (profile->quitting) return;
    profile->quitting = TRUE;
    g_clear_handle_id(&profile->save_timeout, g_source_remove);
    flush_session(profile);
    for (guint i = 0; i < profile->windows->len; i++) {
        Browser *other = g_ptr_array_index(profile->windows, i);
        if (!other->closing && other->window) gtk_window_close(GTK_WINDOW(other->window));
    }
}

static void restore_session(Browser *browser, guint index) {
    if (g_strcmp0(browser->startup_mode, "homepage") == 0) {
        add_tab(browser, browser->homepage && *browser->homepage
            ? browser->homepage : "about:blank");
        return;
    }
    if (g_strcmp0(browser->startup_mode, "blank") == 0) {
        add_tab(browser, "about:blank");
        return;
    }
    guint active;
    g_autofree char *space_id = NULL;
    g_autoptr(GPtrArray) session = tab_session_read_window(browser->state, index, &active, &space_id);
    Space *space = spaces_find(browser->spaces, space_id);
    if (space) browser->spaces->active = space;
    if (!session->len) {
        add_tab(browser, "about:blank");
        return;
    }
    browser->restoring = TRUE;
    BrowserTab *preferred = NULL;
    for (guint i = 0; i < session->len; i++) {
        SessionTab *state = g_ptr_array_index(session, i);
        if (!state->space_id) state->space_id = g_strdup(spaces_home(browser->spaces)->id);
        if (!spaces_find(browser->spaces, state->space_id)) continue;
        BrowserTab *tab = open_tab(browser, state, FALSE);
        if (i == active) preferred = tab;
    }
    present_space(browser, preferred);
}

static gboolean join_split(BrowserTab *active, BrowserTab *next) {
    if (!tab_in_space(active) || !tab_in_space(next) || active == next ||
        active->browser != next->browser) return FALSE;
    Browser *browser = active->browser;
    if (active->state->private_tab != next->state->private_tab) {
        gtk_label_set_text(GTK_LABEL(browser->status), "Choose two tabs of the same privacy type");
        return FALSE;
    }
    ensure_view(active);
    ensure_view(next);
    if (!split_view_add(&browser->split, GTK_WIDGET(active->view), GTK_WIDGET(next->view)))
        return FALSE;
    select_tab(next);
    return TRUE;
}

static void split_add(GtkButton *button, Browser *browser) {
    (void)button;
    BrowserTab *active = current_tab(browser);
    if (!active) return;
    if (split_view_contains(&browser->split, GTK_WIDGET(active->view)) &&
        browser->split.count >= SPLIT_MAX_PAGES) {
        gtk_label_set_text(GTK_LABEL(browser->status), "Split view holds up to four pages");
        return;
    }
    g_autoptr(SessionTab) state = session_tab_new("about:blank", active->state->private_tab);
    BrowserTab *next = open_tab(browser, state, FALSE);
    if (join_split(active, next)) edit_address(NULL, browser);
}

static void split_toggle(GtkButton *button, Browser *browser) {
    GtkWidget *view = GTK_WIDGET(current_view(browser));
    if (!split_view_contains(&browser->split, view)) {
        split_add(button, browser);
        return;
    }
    split_view_separate(&browser->split);
    split_view_present(&browser->split, view);
    update_home(browser, FALSE);
    gtk_widget_grab_focus(gtk_widget_get_visible(browser->home.root) ? browser->home.field : view);
}

static gboolean tab_can_sleep(BrowserTab *tab, gboolean manual) {
    WebKitWebView *view = tab->view;
    Browser *browser = tab->browser;
    if (!view || tab->preview_parent || tab->state->private_tab || browser->closing || browser->restoring ||
        tab_sleep_busy(view) || split_view_contains(&browser->split, GTK_WIDGET(view)))
        return FALSE;
    if (!manual && (tab == current_tab(browser) || tab->state->keep_awake || site_option(tab, "keep-awake") ||
        (tab->state->pinned && tab_in_space(tab)))) return FALSE;
    if (downloads_busy(&browser->profile->downloads, view)) return FALSE;
    if (!manual && tab->state->pinned) {
        g_autoptr(GUri) uri = g_uri_parse(tab->state->uri, G_URI_FLAGS_PARSE_RELAXED, NULL);
        if (uri && g_uri_get_host(uri)) {
            g_autofree char *origin = g_uri_to_string_partial(uri,
                G_URI_HIDE_USERINFO | G_URI_HIDE_QUERY | G_URI_HIDE_FRAGMENT);
            char *path = strstr(origin, "://");
            if (path && (path = strchr(path + 3, '/'))) *path = '\0';
            g_autofree char *group = permission_group_for_origin(origin);
            if (g_key_file_get_boolean(browser->state, group,
                    "WebKitNotificationPermissionRequest", NULL)) return FALSE;
        }
    }
    return TRUE;
}

typedef struct {
    guint64 last_used;
    gboolean manual;
} SleepRequest;

static void sleep_checked(WebKitWebView *view, gboolean safe, int x, int y, gpointer data) {
    g_autofree SleepRequest *request = data;
    BrowserTab *tab = tab_for_view(view);
    if (!tab) return;
    tab->sleep.checking = FALSE;
    Browser *browser = tab->browser;
    if (browser->closing || request->last_used != tab->state->last_used) return;
    if (!safe || !tab_can_sleep(tab, request->manual)) {
        tab->sleep.last_active = g_get_monotonic_time();
        if (request->manual)
            gtk_label_set_text(GTK_LABEL(browser->status), "Page is busy or contains edits. Kept awake.");
        return;
    }
    WebKitWebViewSessionState *snapshot = webkit_web_view_get_session_state(view);
    if (!snapshot) return;
    if (tab == current_tab(browser)) {
        BrowserTab *next = visible_tab(browser, 0);
        if (next == tab) next = visible_tab(browser, 1);
        if (next && next != tab && !next->state->private_tab) select_tab(next);
        else add_tab(browser, "about:blank");
    }
    tab->sleep.snapshot = snapshot;
    tab->sleep.scroll_x = x;
    tab->sleep.scroll_y = y;
    detach_view(tab);
    g_object_set_data(G_OBJECT(tab->page), "sleeping", GINT_TO_POINTER(TRUE));
    refresh_tab_label(tab);
    if (request->manual)
        gtk_label_set_text(GTK_LABEL(browser->status), "Tab asleep. Select it to wake it.");
}

static void request_tab_sleep(BrowserTab *tab, gboolean manual) {
    if (tab->sleep.checking) return;
    if (!tab_can_sleep(tab, manual)) {
        if (manual) gtk_label_set_text(GTK_LABEL(tab->browser->status),
            "Tab left awake. Check for unsaved edits, media, downloads or a split view.");
        return;
    }
    SleepRequest *request = g_new0(SleepRequest, 1);
    request->manual = manual;
    request->last_used = tab->state->last_used;
    tab->sleep.checking = TRUE;
    tab_sleep_check(tab->view, sleep_checked, request);
}

/* Probe a single idle page per tick so a long session never produces a
 * burst of simultaneous JavaScript requests and WebKit state copies. */
static gboolean sleep_idle_tab(gpointer data) {
    Browser *browser = data;
    if (browser->closing) return G_SOURCE_REMOVE;
    guint pace = g_key_file_get_integer(browser->state, "settings", "sleep-pace", NULL);
    if (pace == 3) return G_SOURCE_CONTINUE;
    gint64 now = g_get_monotonic_time();
    BrowserTab *oldest = NULL;
    int pages = gtk_notebook_get_n_pages(GTK_NOTEBOOK(browser->tabs));
    for (int i = 0; i < pages; i++) {
        BrowserTab *tab = tab_at(browser, i);
        if (!tab->view || !tab_sleep_due(&tab->sleep, now, pace) || !tab_can_sleep(tab, FALSE)) continue;
        if (!oldest || tab->sleep.last_active < oldest->sleep.last_active) oldest = tab;
    }
    if (oldest) request_tab_sleep(oldest, FALSE);
    return G_SOURCE_CONTINUE;
}

static void print_page(Browser *browser) {
    WebKitWebView *view = front_view(browser);
    if (!view) return;
    WebKitPrintOperation *operation = webkit_print_operation_new(view);
    webkit_print_operation_run_dialog(operation, GTK_WINDOW(browser->window));
    g_object_unref(operation);
}

static void prepare_site_card(gpointer data) {
    Browser *browser = data;
    BrowserTab *tab = current_tab(browser);
    if (!tab || !tab->view) return;
    Space *space = browser->spaces->active;
    g_autofree char *scope = tab->state->private_tab ? g_strdup("Private tab · Changes last until closed")
        : g_strdup_printf("%s · %s", space->name, !space->shared ? "Separate sign-ins" :
            g_str_equal(space->id, PERSONAL_SPACE_ID) ? "Profile sign-ins" : "Shared sign-ins");
    site_card_update(&browser->card, tab->view, tab->id, tab->state->uri, scope,
                     !tab->filters_off, site_option(tab, "autoplay"), site_option(tab, "keep-awake"));
}

static void open_site_card(Browser *browser) {
    if (browser->folded) toggle_sidebar(NULL, browser);
    gtk_menu_button_popup(GTK_MENU_BUTTON(browser->card.button));
}

static void site_command(gpointer data, SiteCommand action) {
    Browser *browser = data;
    SiteCard *card = &browser->card;
    BrowserTab *tab = current_tab(browser);
    if (!tab || !tab->view || tab->id != card->tab_id) return;
    WebKitWebView *view = tab->view;
    switch (action) {
    case SITE_OPEN:
        navigate(browser, gtk_editable_get_text(GTK_EDITABLE(card->entry)));
        break;
    case SITE_PRINT: print_page(browser); break;
    case SITE_COPY:
        gdk_clipboard_set_text(gtk_widget_get_clipboard(browser->window), tab->state->uri);
        gtk_label_set_text(GTK_LABEL(browser->status), "Address copied");
        break;
    case SITE_RELOAD: webkit_web_view_reload(view); break;
    case SITE_HIDE: show_hidden_elements(NULL, browser); break;
    case SITE_ZOOM_IN: case SITE_ZOOM_OUT: case SITE_ZOOM_RESET: {
        double level = webkit_web_view_get_zoom_level(view);
        level = action == SITE_ZOOM_RESET ? 1.0 : level + (action == SITE_ZOOM_IN ? 0.1 : -0.1);
        webkit_web_view_set_zoom_level(view, CLAMP(level, 0.3, 3.0));
        save_site_zoom(browser, view);
        site_card_zoom(card, webkit_web_view_get_zoom_level(view));
        break;
    }
    case SITE_BLOCK: case SITE_AUTOPLAY: case SITE_AWAKE: {
        if (!tab->site_group) break;
        GKeyFile *settings = tab_settings(tab);
        const char *key = action == SITE_BLOCK ? "filters-off" :
                          action == SITE_AUTOPLAY ? "autoplay" : "keep-awake";
        gboolean value = action == SITE_BLOCK ? !gtk_check_button_get_active(GTK_CHECK_BUTTON(card->block))
            : gtk_check_button_get_active(GTK_CHECK_BUTTON(action == SITE_AUTOPLAY ? card->autoplay : card->awake));
        if (value) g_key_file_set_boolean(settings, tab->site_group, key, TRUE);
        else g_key_file_remove_key(settings, tab->site_group, key, NULL);
        if (!tab->state->private_tab) save_session(browser);
        int count = gtk_notebook_get_n_pages(GTK_NOTEBOOK(browser->tabs));
        for (int i = 0; i < count; i++) {
            BrowserTab *other = tab_at(browser, i);
            if (other->view && tab_settings(other) == settings &&
                g_strcmp0(other->site_group, tab->site_group) == 0) apply_site_options(other, TRUE);
        }
        if (action == SITE_BLOCK) {
            gtk_popover_popdown(GTK_POPOVER(card->popover));
            if (tab_sleep_busy(view))
                gtk_label_set_text(GTK_LABEL(browser->status), "Reload to apply the filter change");
            else webkit_web_view_reload(view);
        }
        break;
    }
    }
}

static void move_tab_to_space(GtkWidget *page, Space *target) {
    BrowserTab *tab = tab_for_page(page);
    if (!tab_in_space(tab) || tab_position(tab) < 0) return;
    Browser *browser = tab->browser;
    Space *from = browser->spaces->active;
    if (browser->closing || target == from || !g_ptr_array_find(browser->spaces->items, target, NULL)) return;
    gboolean follow = current_tab(browser) == tab;
    gboolean reload = !tab->state->private_tab && !(from->shared && target->shared);
    const char *uri = tab->state->uri;
    if (reload && !address_is_web(uri) && !g_str_equal(uri, "about:blank") &&
        !g_str_has_prefix(uri, "file:///")) {
        gtk_label_set_text(GTK_LABEL(browser->status), "This page cannot be reloaded in a different space.");
        return;
    }
    if (tab->view && split_view_contains(&browser->split, GTK_WIDGET(tab->view))) {
        split_view_separate(&browser->split);
        split_view_present(&browser->split, GTK_WIDGET(current_view(browser)));
        update_home(browser, FALSE);
    }
    if (reload) {
        /* A WebKit session snapshot may contain page data and form values.
         * Carry only the URL and tab preferences across isolated stores. */
        discard_previews(browser, tab->id);
        if (tab->view) detach_view(tab);
        tab_sleep_clear(&tab->sleep);
        tab->sleep = (TabSleep){0};
        g_clear_pointer(&tab->site_group, g_free);
        g_clear_pointer(&tab->state->title, g_free);
        tab->filters_off = FALSE;
        g_object_set_data(G_OBJECT(page), "sleeping", NULL);
        gtk_image_clear(GTK_IMAGE(tab->icon));
        gtk_widget_set_visible(tab->icon, FALSE);
        tab_sidebar_update_icon(page, NULL, FALSE, tab->muted);
        refresh_tab_label(tab);
    } else {
        int count = gtk_notebook_get_n_pages(GTK_NOTEBOOK(browser->tabs));
        for (int i = 0; i < count; i++) {
            BrowserTab *peek = tab_at(browser, i);
            if (peek->preview_parent == tab->id) {
                g_free(peek->state->space_id);
                peek->state->space_id = g_strdup(target->id);
            }
        }
    }
    g_free(tab->state->space_id);
    tab->state->space_id = g_strdup(target->id);
    if (follow) {
        browser->spaces->active = target;
        present_space(browser, tab);
    } else {
        gtk_widget_set_visible(page, FALSE);
        tab_sidebar_refresh(&browser->sidebar);
        save_session(browser);
    }
}

static void tab_command(GtkWidget *page, TabAction action) {
    BrowserTab *tab = tab_for_page(page);
    if (!tab_in_space(tab) || tab_position(tab) < 0) return;
    Browser *browser = tab->browser;
    switch (action) {
    case TAB_INFO:
        select_tab(tab);
        if (g_str_equal(tab->state->uri, "about:blank")) edit_address(NULL, browser);
        else open_site_card(browser);
        break;
    case TAB_PIN: set_tab_pinned(tab, !tab->state->pinned); break;
    case TAB_SLEEP:
        if (tab->view) request_tab_sleep(tab, TRUE);
        else ensure_view(tab);
        break;
    case TAB_KEEP_AWAKE:
        tab->state->keep_awake = !tab->state->keep_awake;
        g_object_set_data(G_OBJECT(page), "keep-awake", GINT_TO_POINTER(tab->state->keep_awake));
        if (tab->state->keep_awake) ensure_view(tab);
        save_session(browser);
        break;
    case TAB_RELOAD:
        if (tab->view) webkit_web_view_reload(tab->view);
        else ensure_view(tab);
        break;
    case TAB_DUPLICATE: {
        g_autoptr(SessionTab) state = session_tab_copy(tab->state);
        state->pinned = FALSE;
        open_tab(browser, state, TRUE);
        break;
    }
    case TAB_COPY_ADDRESS:
        gdk_clipboard_set_text(gtk_widget_get_clipboard(browser->window), tab->state->uri);
        break;
    case TAB_MUTE:
        tab->muted = !tab->muted;
        if (tab->view) webkit_web_view_set_is_muted(tab->view, tab->muted);
        else tab_sidebar_update_icon(page, NULL, FALSE, tab->muted);
        break;
    case TAB_MOVE:
        space_panel_move_tab(&browser->space_panel, page, tab->state->private_tab, move_tab_to_space);
        break;
    case TAB_SPLIT:
        if (tab == current_tab(browser)) split_toggle(NULL, browser);
        else if (!join_split(current_tab(browser), tab))
            gtk_label_set_text(GTK_LABEL(browser->status), "Select a different tab of the same privacy type. A split holds four pages.");
        break;
    case TAB_CLOSE:
        close_tab(NULL, page);
        break;
    case TAB_CLOSE_BELOW: case TAB_CLOSE_OTHERS: {
        int start = action == TAB_CLOSE_BELOW ? tab_position(tab) + 1 : 0;
        int count = gtk_notebook_get_n_pages(GTK_NOTEBOOK(browser->tabs));
        /* Never remove pinned tabs or cross the private browsing boundary. */
        select_tab(tab);
        for (int i = count - 1; i >= start; i--) {
            BrowserTab *other = tab_at(browser, i);
            if (other != tab && tab_in_space(other) && !other->state->pinned &&
                other->state->private_tab == tab->state->private_tab)
                close_tab(NULL, other->page);
        }
        break;
    }
    }
}

static gboolean drop_tab(GtkWidget *page, GtkWidget *destination) {
    BrowserTab *tab = tab_for_page(page);
    if (!tab_in_space(tab) || tab_position(tab) < 0) return FALSE;
    Browser *browser = tab->browser;
    if (!destination) return join_split(current_tab(browser), tab);
    BrowserTab *target = tab_for_page(destination);
    if (!tab_in_space(target) || tab == target || target->browser != browser || tab_position(target) < 0)
        return FALSE;
    gboolean pinned = target->state->pinned;
    int index = tab_position(target);
    if (pinned != tab->state->pinned) set_tab_pinned(tab, pinned);
    gtk_notebook_reorder_child(GTK_NOTEBOOK(browser->tabs), page, index);
    return TRUE;
}

static const TabActions tab_actions = {tab_command, drop_tab};

static void pip_finished(GObject *object, GAsyncResult *result, gpointer user_data) {
    Browser *browser = user_data;
    GError *error = NULL;
    JSCValue *value = webkit_web_view_evaluate_javascript_finish(
        WEBKIT_WEB_VIEW(object), result, &error);
    gboolean ok = value && jsc_value_to_boolean(value);
    if (!browser->closing) gtk_label_set_text(GTK_LABEL(browser->status),
        ok ? "Picture-in-picture requested" :
        (error ? error->message : "Picture-in-picture is unavailable for this video"));
    if (value) g_object_unref(value);
    g_clear_error(&error);
}

static void request_pip(GtkButton *button, Browser *browser) {
    (void)button;
    WebKitWebView *view = current_view(browser);
    if (!view) return;
    const char *script =
        "(()=>{const v=document.pictureInPictureElement||document.querySelector('video');"
        "if(!v||!v.requestPictureInPicture)return false;"
        "v.requestPictureInPicture().catch(()=>{});return true;})()";
    webkit_web_view_evaluate_javascript(view, script, -1, NULL, NULL, NULL,
                                        pip_finished, browser);
}


static const char *builtin_filter_json =
"[{\"trigger\":{\"url-filter\":\"doubleclick\\\\.net\",\"load-type\":[\"third-party\"]},\"action\":{\"type\":\"block\"}},"
"{\"trigger\":{\"url-filter\":\"googlesyndication\\\\.com\",\"load-type\":[\"third-party\"]},\"action\":{\"type\":\"block\"}},"
"{\"trigger\":{\"url-filter\":\"google-analytics\\\\.com\",\"load-type\":[\"third-party\"]},\"action\":{\"type\":\"block\"}},"
"{\"trigger\":{\"url-filter\":\"googletagmanager\\\\.com\",\"load-type\":[\"third-party\"]},\"action\":{\"type\":\"block\"}},"
"{\"trigger\":{\"url-filter\":\"adservice\\\\.google\\\\.com\",\"load-type\":[\"third-party\"]},\"action\":{\"type\":\"block\"}},"
"{\"trigger\":{\"url-filter\":\"connect\\\\.facebook\\\\.net\",\"load-type\":[\"third-party\"]},\"action\":{\"type\":\"block\"}},"
"{\"trigger\":{\"url-filter\":\"amazon-adsystem\\\\.com\",\"load-type\":[\"third-party\"]},\"action\":{\"type\":\"block\"}},"
"{\"trigger\":{\"url-filter\":\"taboola\\\\.com\",\"load-type\":[\"third-party\"]},\"action\":{\"type\":\"block\"}},"
"{\"trigger\":{\"url-filter\":\"outbrain\\\\.com\",\"load-type\":[\"third-party\"]},\"action\":{\"type\":\"block\"}},"
"{\"trigger\":{\"url-filter\":\"scorecardresearch\\\\.com\",\"load-type\":[\"third-party\"]},\"action\":{\"type\":\"block\"}},"
"{\"trigger\":{\"url-filter\":\"hotjar\\\\.com\",\"load-type\":[\"third-party\"]},\"action\":{\"type\":\"block\"}},"
"{\"trigger\":{\"url-filter\":\".*\"},\"action\":{\"type\":\"css-display-none\",\"selector\":\".adsbygoogle, [id*=ad-container], [id*=google_ads], [class*=ad-slot], [class*=advertisement], [aria-label*=advertisement i], iframe[src*=doubleclick]\"}}]";

static void refresh_window_filters(Browser *browser) {
    if (browser->closing || !browser->tabs) return;
    int count = gtk_notebook_get_n_pages(GTK_NOTEBOOK(browser->tabs));
    for (int i = 0; i < count; i++) {
        BrowserTab *tab = tab_at(browser, i);
        if (!tab->view) continue;
        refresh_view_filters(tab);
        if (browser->profile->filters_prepared && tab->waiting_for_filter) {
            tab->waiting_for_filter = FALSE;
            webkit_web_view_load_uri(tab->view, tab->state->uri);
        }
    }
}

static void refresh_all_filters(Browser *browser) {
    GPtrArray *windows = browser->profile->windows;
    for (guint i = 0; i < windows->len; i++) refresh_window_filters(g_ptr_array_index(windows, i));
}

static void filter_saved(GObject *source, GAsyncResult *result, gpointer user_data) {
    (void)source;
    Browser *browser = user_data;
    GError *error = NULL;
    WebKitUserContentFilter *filter =
        webkit_user_content_filter_store_save_finish(browser->filter_store, result, &error);
    if (!filter) {
        g_warning("Could not compile built-in content filters: %s",
                  error ? error->message : "unknown error");
        g_clear_error(&error);
    } else {
        if (browser->content_filter) webkit_user_content_filter_unref(browser->content_filter);
        browser->content_filter = filter;
    }
    browser->filters_prepared = TRUE;
    refresh_all_filters(browser);
}

typedef struct {
    Browser *browser;
    char *name;
    char *path;
    char *filter_id;
    guint accepted;
    guint skipped;
} ImportedFilterContext;

static void imported_filter_free(gpointer data) {
    ImportedFilter *entry = data;
    if (!entry) return;
    g_free(entry->name);
    g_free(entry->path);
    g_free(entry->filter_id);
    if (entry->filter) webkit_user_content_filter_unref(entry->filter);
    if (entry->row) g_object_unref(entry->row);
    g_free(entry);
}

static void apply_custom_filters(Browser *browser, WebKitUserContentManager *manager) {
    if (!manager) return;
    for (guint i = 0; browser->filter_entries && i < browser->filter_entries->len; i++) {
        ImportedFilter *entry = g_ptr_array_index(browser->filter_entries, i);
        if (entry->enabled && entry->filter)
            webkit_user_content_manager_add_filter(manager, entry->filter);
    }
}

static void imported_filter_saved(GObject *source, GAsyncResult *result,
                                  gpointer user_data) {
    (void)source;
    ImportedFilterContext *context = user_data;
    Browser *browser = context->browser;
    if (browser->closing) browser = active_browser(browser);
    GError *error = NULL;
    WebKitUserContentFilter *filter =
        webkit_user_content_filter_store_save_finish(WEBKIT_USER_CONTENT_FILTER_STORE(source),
                                                       result, &error);
    if (!browser || !filter) {
        if (filter) webkit_user_content_filter_unref(filter);
        if (browser) gtk_label_set_text(GTK_LABEL(browser->status),
            error ? error->message : "Could not compile imported filter list");
        g_clear_error(&error);
        g_free(context->name);
        g_free(context->path);
        g_free(context->filter_id);
        g_free(context);
        return;
    }
    for (guint i = 0; i < browser->filter_entries->len; i++) {
        ImportedFilter *previous = g_ptr_array_index(browser->filter_entries, i);
        if (g_strcmp0(previous->filter_id, context->filter_id) != 0) continue;
        if (previous->row) {
            GtkWidget *parent = gtk_widget_get_parent(previous->row);
            if (parent && GTK_IS_LIST_BOX(parent))
                gtk_list_box_remove(GTK_LIST_BOX(parent), previous->row);
        }
        g_ptr_array_remove_index(browser->filter_entries, i);
        break;
    }
    ImportedFilter *entry = g_new0(ImportedFilter, 1);
    entry->name = g_strdup(context->name);
    entry->path = g_strdup(context->path);
    entry->filter_id = g_strdup(context->filter_id);
    entry->filter = filter;
    entry->enabled = g_key_file_get_boolean(browser->state, "filter-lists",
                                              entry->filter_id, NULL) ||
                     !g_key_file_has_key(browser->state, "filter-lists",
                                         entry->filter_id, NULL);
    entry->accepted = context->accepted;
    entry->skipped = context->skipped;
    g_ptr_array_add(browser->filter_entries, entry);
    refresh_all_filters(browser);
    char *message = g_strdup_printf(
        "Imported %s: %u supported rules; %u lines skipped",
        context->name, context->accepted, context->skipped);
    gtk_label_set_text(GTK_LABEL(browser->status), message);
    g_free(message);
    g_free(context->name);
    g_free(context->path);
    g_free(context->filter_id);
    g_free(context);
}

static void compile_filter_file(Browser *browser, const char *path,
                                const char *name) {
    char *contents = NULL;
    GError *error = NULL;
    if (!g_file_get_contents(path, &contents, NULL, &error)) {
        gtk_label_set_text(GTK_LABEL(browser->status),
            error ? error->message : "Could not read filter list");
        g_clear_error(&error);
        return;
    }
    FilterParseStats stats;
    char *json = filters_convert_abp(contents, &stats);
    g_free(contents);
    if (stats.accepted == 0) {
        char *message = g_strdup_printf(
            "%s: no supported rules found (%u lines skipped)",
            name, stats.skipped);
        gtk_label_set_text(GTK_LABEL(browser->status), message);
        g_free(message);
        g_free(json);
        return;
    }
    char *id = g_compute_checksum_for_string(G_CHECKSUM_SHA256, path, -1);
    char *filter_id = g_strdup_printf("abp-%s", id);
    ImportedFilterContext *context = g_new0(ImportedFilterContext, 1);
    context->browser = browser;
    context->name = g_strdup(name);
    context->path = g_strdup(path);
    context->filter_id = g_strdup(filter_id);
    context->accepted = stats.accepted;
    context->skipped = stats.skipped;
    GBytes *bytes = g_bytes_new_take(json, strlen(json));
    webkit_user_content_filter_store_save(browser->filter_store, filter_id,
        bytes, NULL, imported_filter_saved, context);
    g_bytes_unref(bytes);
    g_free(filter_id);
    g_free(id);
}

typedef struct {
    Browser *browser;
    SoupMessage *message;
    char *url;
    char *name;
    char *path;
    char *filter_id;
} RemoteFilterContext;

static void remote_filter_context_free(RemoteFilterContext *context) {
    if (!context) return;
    g_clear_object(&context->message);
    g_free(context->url);
    g_free(context->name);
    g_free(context->path);
    g_free(context->filter_id);
    g_free(context);
}

static void remote_filter_downloaded(GObject *source, GAsyncResult *result,
                                     gpointer user_data) {
    RemoteFilterContext *context = user_data;
    Browser *browser = context->browser;
    GError *error = NULL;
    GBytes *bytes = soup_session_send_and_read_finish(
        SOUP_SESSION(source), result, &error);
    if (browser->closing) browser = active_browser(browser);
    if (!browser) {
        g_clear_pointer(&bytes, g_bytes_unref);
        g_clear_error(&error);
        remote_filter_context_free(context);
        return;
    }
    guint status = soup_message_get_status(context->message);
    if (!bytes || !SOUP_STATUS_IS_SUCCESSFUL(status)) {
        char *message = g_strdup_printf("Could not update %s (HTTP %u): %s",
            context->name, status, error ? error->message : "request failed");
        gtk_label_set_text(GTK_LABEL(browser->status), message);
        g_free(message);
        g_clear_error(&error);
        if (bytes) g_bytes_unref(bytes);
        if (g_file_test(context->path, G_FILE_TEST_IS_REGULAR))
            compile_filter_file(browser, context->path, context->name);
        remote_filter_context_free(context);
        return;
    }
    gsize length = 0;
    gconstpointer data = g_bytes_get_data(bytes, &length);
    if (!g_file_set_contents(context->path, data, (gssize)length, &error)) {
        gtk_label_set_text(GTK_LABEL(browser->status),
            error ? error->message : "Could not save remote filter list");
        g_clear_error(&error);
    } else {
        g_key_file_set_string(browser->state, "filter-sources",
                              context->filter_id, context->url);
        save_session(browser);
        compile_filter_file(browser, context->path, context->name);
        gtk_label_set_text(GTK_LABEL(browser->status),
                           "Remote filter list downloaded and compiled");
    }
    g_bytes_unref(bytes);
    remote_filter_context_free(context);
}

static void fetch_remote_filter_list(Browser *browser, const char *url) {
    GError *error = NULL;
    GUri *parsed = g_uri_parse(url, G_URI_FLAGS_NONE, &error);
    const char *scheme = parsed ? g_uri_get_scheme(parsed) : NULL;
    const char *host = parsed ? g_uri_get_host(parsed) : NULL;
    if (!parsed || !host ||
        !(g_strcmp0(scheme, "https") == 0 || g_strcmp0(scheme, "http") == 0) ||
        g_uri_get_userinfo(parsed)) {
        gtk_label_set_text(GTK_LABEL(browser->status),
            error ? error->message : "Enter a valid HTTP or HTTPS filter-list URL");
        g_clear_error(&error);
        if (parsed) g_uri_unref(parsed);
        return;
    }
    char *hash = g_compute_checksum_for_string(G_CHECKSUM_SHA256, url, -1);
    char *filename = g_strdup_printf("remote-%.20s.txt", hash);
    char *path = g_build_filename(browser->filter_lists_path, filename, NULL);
    char *path_hash = g_compute_checksum_for_string(G_CHECKSUM_SHA256, path, -1);
    char *filter_id = g_strdup_printf("abp-%s", path_hash);
    RemoteFilterContext *context = g_new0(RemoteFilterContext, 1);
    context->browser = browser;
    context->url = g_strdup(url);
    context->name = g_strdup_printf("%s (remote)", host);
    context->path = path;
    context->filter_id = filter_id;
    context->message = soup_message_new("GET", url);
    g_free(path_hash);
    g_free(filename);
    g_free(hash);
    g_uri_unref(parsed);
    if (!context->message) {
        gtk_label_set_text(GTK_LABEL(browser->status), "Could not create HTTP request");
        remote_filter_context_free(context);
        return;
    }
    soup_session_send_and_read_async(browser->http_session, context->message,
        G_PRIORITY_DEFAULT, NULL, remote_filter_downloaded, context);
}

static void add_remote_filter_clicked(GtkButton *button, gpointer user_data) {
    (void)button;
    GtkWidget *entry = GTK_WIDGET(user_data);
    Browser *browser = g_object_get_data(G_OBJECT(entry), "browser");
    const char *url = gtk_editable_get_text(GTK_EDITABLE(entry));
    if (browser && url && *url) fetch_remote_filter_list(browser, url);
}

static void import_filter_opened(GObject *source, GAsyncResult *result,
                                 gpointer user_data) {
    Browser *browser = user_data;
    GError *error = NULL;
    GFile *source_file = gtk_file_dialog_open_finish(
        GTK_FILE_DIALOG(source), result, &error);
    if (browser->closing) {
        g_clear_object(&source_file);
        g_clear_error(&error);
        g_object_unref(source);
        return;
    }
    if (!source_file) {
        if (error && !g_error_matches(error, G_IO_ERROR,
                                      G_IO_ERROR_CANCELLED))
            gtk_label_set_text(GTK_LABEL(browser->status), error->message);
        g_clear_error(&error);
        g_object_unref(source);
        return;
    }
    char *name = g_file_get_basename(source_file);
    if (name && g_str_has_suffix(name, ".txt")) {
        char *destination = g_build_filename(browser->filter_lists_path,
                                              name, NULL);
        GFile *destination_file = g_file_new_for_path(destination);
        if (g_file_copy(source_file, destination_file, G_FILE_COPY_OVERWRITE,
                        NULL, NULL, NULL, &error)) {
            compile_filter_file(browser, destination, name);
        } else {
            gtk_label_set_text(GTK_LABEL(browser->status),
                error ? error->message : "Could not import filter list");
            g_clear_error(&error);
        }
        g_object_unref(destination_file);
        g_free(destination);
    } else {
        gtk_label_set_text(GTK_LABEL(browser->status),
                           "Choose a .txt filter-list file");
    }
    g_free(name);
    g_object_unref(source_file);
    g_object_unref(source);
}

static void import_filter_clicked(GtkButton *button, Browser *browser) {
    (void)button;
    GtkFileDialog *dialog = gtk_file_dialog_new();
    gtk_file_dialog_set_title(dialog, "Import ABP-style filter list");
    gtk_file_dialog_open(dialog, GTK_WINDOW(browser->window), NULL,
                         import_filter_opened, browser);
}

static void filter_toggle_changed(GtkCheckButton *button, gpointer user_data) {
    ImportedFilter *entry = user_data;
    Browser *browser = g_object_get_data(G_OBJECT(button), "browser");
    if (!browser) return;
    entry->enabled = gtk_check_button_get_active(button);
    g_key_file_set_boolean(browser->state, "filter-lists", entry->filter_id, entry->enabled);
    save_session(browser);
    refresh_all_filters(browser);
}

typedef struct { Browser *browser; ImportedFilter *entry; GtkWidget *button; } FilterRemoveContext;

static void filter_removed(GObject *source, GAsyncResult *result, gpointer user_data) {
    FilterRemoveContext *context = user_data;
    Browser *browser = context->browser;
    GError *error = NULL;
    gboolean ok = webkit_user_content_filter_store_remove_finish(
        WEBKIT_USER_CONTENT_FILTER_STORE(source), result, &error);
    if (browser->closing) browser = active_browser(browser);
    if (!browser || !g_ptr_array_find(browser->filter_entries, context->entry, NULL)) {
        g_clear_error(&error);
        g_clear_object(&context->button);
        g_free(context);
        return;
    }
    if (!ok) {
        gtk_label_set_text(GTK_LABEL(browser->status),
            error ? error->message : "Could not remove compiled filter");
        g_clear_error(&error);
        if (context->button) gtk_widget_set_sensitive(context->button, TRUE);
        g_clear_object(&context->button);
        g_free(context);
        return;
    }
    ImportedFilter *entry = context->entry;
    g_remove(entry->path);
    g_key_file_remove_key(browser->state, "filter-lists", entry->filter_id, NULL);
    g_key_file_remove_key(browser->state, "filter-sources", entry->filter_id, NULL);
    if (entry->row) {
        GtkWidget *parent = gtk_widget_get_parent(entry->row);
        if (parent && GTK_IS_LIST_BOX(parent))
            gtk_list_box_remove(GTK_LIST_BOX(parent), entry->row);
        g_object_unref(entry->row);
        entry->row = NULL;
    }
    g_ptr_array_remove(browser->filter_entries, entry);
    refresh_all_filters(browser);
    save_session(browser);
    gtk_label_set_text(GTK_LABEL(browser->status), "Filter list removed");
    g_clear_object(&context->button);
    g_free(context);
}

static void remove_filter_clicked(GtkButton *button, gpointer user_data) {
    (void)user_data;
    Browser *browser = g_object_get_data(G_OBJECT(button), "browser");
    ImportedFilter *entry = g_object_get_data(G_OBJECT(button), "filter-entry");
    if (!browser || !entry) return;
    FilterRemoveContext *context = g_new0(FilterRemoveContext, 1);
    context->browser = browser;
    context->entry = entry;
    context->button = GTK_WIDGET(g_object_ref(button));
    gtk_widget_set_sensitive(GTK_WIDGET(button), FALSE);
    webkit_user_content_filter_store_remove(browser->filter_store,
        entry->filter_id, NULL, filter_removed, context);
}


static void apply_user_scripts(Browser *browser, WebKitUserContentManager *manager,
                               gboolean private_tab) {
    if (private_tab || !browser->userscripts_path) return;
    /* A manager also owns the extension, form and privacy scripts. Refresh
     * only the scripts installed by the userscript manager. */
    GPtrArray *scripts = g_object_get_data(G_OBJECT(manager), "userscript-handles");
    if (!scripts) {
        scripts = g_ptr_array_new_with_free_func((GDestroyNotify)webkit_user_script_unref);
        g_object_set_data_full(G_OBJECT(manager), "userscript-handles", scripts,
                               (GDestroyNotify)g_ptr_array_unref);
    } else {
        for (guint i = 0; i < scripts->len; i++)
            webkit_user_content_manager_remove_script(manager, g_ptr_array_index(scripts, i));
        g_ptr_array_set_size(scripts, 0);
    }
    GDir *dir = g_dir_open(browser->userscripts_path, 0, NULL);
    if (!dir) return;
    const char *name;
    while ((name = g_dir_read_name(dir))) {
        if (!g_str_has_suffix(name, ".js")) continue;
        char *path = g_build_filename(browser->userscripts_path, name, NULL);
        char *source = NULL;
        gsize source_length = 0;
        gboolean enabled = !g_key_file_has_key(browser->state, "userscripts", name, NULL) ||
            g_key_file_get_boolean(browser->state, "userscripts", name, NULL);
        if (enabled && g_file_get_contents(path, &source, &source_length, NULL) &&
            userscript_source_is_valid(source, source_length)) {
            char **allow = userscript_allow_list(source);
            char **block = userscript_block_list(source);
            if (allow) {
                WebKitUserScriptInjectionTime injection_time =
                    userscript_run_at(source) == USERSCRIPT_RUN_AT_DOCUMENT_START
                    ? WEBKIT_USER_SCRIPT_INJECT_AT_DOCUMENT_START
                    : WEBKIT_USER_SCRIPT_INJECT_AT_DOCUMENT_END;
                WebKitUserScript *script = webkit_user_script_new(source,
                    WEBKIT_USER_CONTENT_INJECT_ALL_FRAMES,
                    injection_time,
                    (const char * const *)allow,
                    (const char * const *)block);
                webkit_user_content_manager_add_script(manager, script);
                g_ptr_array_add(scripts, script);
                g_strfreev(allow);
            }
            g_strfreev(block);
        }
        g_free(source);
        g_free(path);
    }
    g_dir_close(dir);
}

static void refresh_user_scripts(Browser *browser);

static void userscript_imported(GObject *source, GAsyncResult *result,
                                gpointer user_data) {
    Browser *browser = user_data;
    GError *error = NULL;
    GFile *file = gtk_file_dialog_open_finish(GTK_FILE_DIALOG(source), result, &error);
    if (browser->closing) {
        g_clear_object(&file);
        g_clear_error(&error);
        g_object_unref(source);
        return;
    }
    if (!file) {
        if (error && !g_error_matches(error, G_IO_ERROR, G_IO_ERROR_CANCELLED))
            gtk_label_set_text(GTK_LABEL(browser->status), error->message);
        g_clear_error(&error); g_object_unref(source); return;
    }
    char *name = g_file_get_basename(file);
    char *file_path = g_file_get_path(file);
    char *contents = NULL;
    gsize contents_length = 0;
    char *destination = name ? g_build_filename(browser->userscripts_path, name, NULL) : NULL;
    if (!name || !g_str_has_suffix(name, ".js") || !file_path ||
        !g_file_get_contents(file_path, &contents, &contents_length, &error)) {
        gtk_label_set_text(GTK_LABEL(browser->status), "Choose a readable .js userscript");
    } else if (!userscript_source_is_valid(contents, contents_length)) {
        gtk_label_set_text(GTK_LABEL(browser->status),
            "Userscript must be valid UTF-8 text no larger than 2 MiB");
    } else {
        char **patterns = userscript_allow_list(contents);
        if (!patterns) {
            gtk_label_set_text(GTK_LABEL(browser->status),
                "Userscript needs a valid HTTP(S) // @match pattern");
        } else if (g_file_test(destination, G_FILE_TEST_EXISTS)) {
            gtk_label_set_text(GTK_LABEL(browser->status),
                "A userscript with that filename is already installed");
        } else if (!g_file_set_contents(destination, contents, -1, &error)) {
            gtk_label_set_text(GTK_LABEL(browser->status), error->message);
        } else {
            g_key_file_set_boolean(browser->state, "userscripts", name, TRUE);
            refresh_user_scripts(browser);
            save_session(browser);
            gtk_label_set_text(GTK_LABEL(browser->status), "Userscript imported; reload matching pages to apply it");
        }
        g_strfreev(patterns);
    }
    g_clear_error(&error); g_free(contents); g_free(destination); g_free(file_path);
    g_free(name); g_object_unref(file); g_object_unref(source);
}


typedef struct { Browser *browser; char *filename; } UserScriptAction;

static void user_script_action_free(gpointer data, GClosure *closure) {
    (void)closure;
    UserScriptAction *action = data;
    if (!action) return;
    g_free(action->filename);
    g_free(action);
}

static void refresh_window_scripts(Browser *browser) {
    int count = gtk_notebook_get_n_pages(GTK_NOTEBOOK(browser->tabs));
    for (int i = 0; i < count; i++) {
        GtkWidget *page = gtk_notebook_get_nth_page(GTK_NOTEBOOK(browser->tabs), i);
        WebKitUserContentManager *manager = g_object_get_data(G_OBJECT(page), "content-manager");
        if (manager) {
            apply_user_scripts(browser, manager, tab_for_page(page)->state->private_tab);
        }
    }
}

static void refresh_user_scripts(Browser *browser) {
    GPtrArray *windows = browser->profile->windows;
    for (guint i = 0; i < windows->len; i++) {
        Browser *other = g_ptr_array_index(windows, i);
        if (!other->closing) refresh_window_scripts(other);
    }
}

static void user_script_toggle(GtkCheckButton *button, gpointer user_data) {
    UserScriptAction *action = user_data;
    g_key_file_set_boolean(action->browser->state, "userscripts", action->filename,
                           gtk_check_button_get_active(button));
    save_session(action->browser);
    refresh_user_scripts(action->browser);
}

static void user_script_remove(GtkButton *button, gpointer user_data) {
    UserScriptAction *action = user_data;
    char *path = g_build_filename(action->browser->userscripts_path, action->filename, NULL);
    if (g_remove(path) == 0) {
        g_key_file_remove_key(action->browser->state, "userscripts", action->filename, NULL);
        save_session(action->browser);
        GtkWidget *row = g_object_get_data(G_OBJECT(button), "script-row");
        GtkWidget *parent = row ? gtk_widget_get_parent(row) : NULL;
        if (parent && GTK_IS_LIST_BOX(parent)) gtk_list_box_remove(GTK_LIST_BOX(parent), row);
        refresh_user_scripts(action->browser);
        gtk_label_set_text(GTK_LABEL(action->browser->status), "Userscript removed");
    } else {
        gtk_label_set_text(GTK_LABEL(action->browser->status), "Could not remove userscript file");
    }
    g_free(path);
}

static void userscript_exported(GObject *source, GAsyncResult *result,
                                gpointer user_data) {
    UserScriptAction *action = user_data;
    GError *error = NULL;
    GFile *destination = gtk_file_dialog_save_finish(GTK_FILE_DIALOG(source),
                                                      result, &error);
    if (action->browser->closing) {
        g_clear_object(&destination);
        g_clear_error(&error);
        user_script_action_free(action, NULL);
        g_object_unref(source);
        return;
    }
    if (destination) {
        char *source_path = g_build_filename(action->browser->userscripts_path,
                                               action->filename, NULL);
        GFile *source_file = g_file_new_for_path(source_path);
        if (!g_file_copy(source_file, destination, G_FILE_COPY_OVERWRITE,
                         NULL, NULL, NULL, &error)) {
            gtk_label_set_text(GTK_LABEL(action->browser->status),
                error ? error->message : "Could not export userscript");
        } else {
            gtk_label_set_text(GTK_LABEL(action->browser->status),
                               "Userscript exported");
        }
        g_object_unref(source_file);
        g_object_unref(destination);
        g_free(source_path);
    } else if (error && !g_error_matches(error, G_IO_ERROR, G_IO_ERROR_CANCELLED)) {
        gtk_label_set_text(GTK_LABEL(action->browser->status), error->message);
    }
    g_clear_error(&error);
    user_script_action_free(action, NULL);
    g_object_unref(source);
}

static void user_script_export(GtkButton *button, gpointer user_data) {
    (void)button;
    UserScriptAction *action = user_data;
    GtkFileDialog *dialog = gtk_file_dialog_new();
    gtk_file_dialog_set_title(dialog, "Export userscript");
    gtk_file_dialog_set_initial_name(dialog, action->filename);
    UserScriptAction *context = g_new0(UserScriptAction, 1);
    context->browser = action->browser;
    context->filename = g_strdup(action->filename);
    gtk_file_dialog_save(dialog, GTK_WINDOW(action->browser->window), NULL,
                         userscript_exported, context);
    g_object_unref(dialog);
}

static void show_userscript_manager(GtkButton *button, Browser *browser) {
    (void)button;
    GtkWidget *window = gtk_window_new();
    gtk_window_set_title(GTK_WINDOW(window), "Userscripts");
    gtk_window_set_default_size(GTK_WINDOW(window), 620, 440);
    gtk_window_set_transient_for(GTK_WINDOW(window), GTK_WINDOW(browser->window));
    gtk_window_set_destroy_with_parent(GTK_WINDOW(window), TRUE);
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_widget_set_margin_start(box, 12);
    gtk_widget_set_margin_end(box, 12);
    gtk_widget_set_margin_top(box, 12);
    gtk_widget_set_margin_bottom(box, 12);
    gtk_window_set_child(GTK_WINDOW(window), box);
    GtkWidget *description = gtk_label_new(
        "Enable or disable imported scripts. Scripts run on declared @match sites at their "
        "configured document start/end timing, and never in private tabs. Reload pages after changes.");
    gtk_label_set_wrap(GTK_LABEL(description), TRUE);
    gtk_label_set_xalign(GTK_LABEL(description), 0.0f);
    gtk_box_append(GTK_BOX(box), description);
    GtkWidget *scroll = gtk_scrolled_window_new();
    gtk_widget_set_vexpand(scroll, TRUE);
    GtkWidget *list = gtk_list_box_new();
    gtk_list_box_set_selection_mode(GTK_LIST_BOX(list), GTK_SELECTION_NONE);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll), list);
    gtk_box_append(GTK_BOX(box), scroll);
    GDir *dir = g_dir_open(browser->userscripts_path, 0, NULL);
    const char *name;
    while (dir && (name = g_dir_read_name(dir))) {
        if (!g_str_has_suffix(name, ".js")) continue;
        GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
        char *script_path = g_build_filename(browser->userscripts_path, name, NULL);
        char *script_source = NULL;
        char *script_title = NULL;
        char *script_version = NULL;
        char *script_description = NULL;
        char *compatibility_warning = NULL;
        char *match_label = g_strdup("No valid site matches");
        char *match_tooltip = NULL;
        if (g_file_get_contents(script_path, &script_source, NULL, NULL)) {
            script_title = userscript_metadata_value(script_source, "name");
            script_version = userscript_metadata_value(script_source, "version");
            script_description = userscript_metadata_value(script_source, "description");
            char **grants = userscript_metadata_values(script_source, "grant");
            GPtrArray *unsupported = g_ptr_array_new_with_free_func(g_free);
            for (gsize grant_index = 0; grants && grants[grant_index]; grant_index++) {
                if (!g_str_equal(grants[grant_index], "none")) {
                    g_ptr_array_add(unsupported, g_strdup(grants[grant_index]));
                }
            }
            char *required_script = userscript_metadata_value(script_source, "require");
            if (required_script)
                g_ptr_array_add(unsupported, g_strdup("@require"));
            if (unsupported->len) {
                g_ptr_array_add(unsupported, NULL);
                char *joined = g_strjoinv(", ", (char **)unsupported->pdata);
                compatibility_warning = g_strdup_printf("Unsupported metadata: %s", joined);
                g_free(joined);
            }
            g_ptr_array_unref(unsupported);
            g_strfreev(grants);
            g_free(required_script);
            char **patterns = userscript_allow_list(script_source);
            if (patterns) {
                guint pattern_count = g_strv_length(patterns);
                g_free(match_label);
                match_label = g_strdup_printf("%u URL patterns", pattern_count);
                match_tooltip = g_strjoinv("\n", patterns);
                g_strfreev(patterns);
            }
        }
        char *display_label = script_title
            ? (script_version ? g_strdup_printf("%s (%s)", script_title, script_version)
                              : g_strdup(script_title))
            : g_strdup(name);
        GtkWidget *toggle = gtk_check_button_new_with_label(display_label);
        if (script_description)
            gtk_widget_set_tooltip_text(toggle, script_description);
        gboolean enabled = !g_key_file_has_key(browser->state, "userscripts", name, NULL) ||
            g_key_file_get_boolean(browser->state, "userscripts", name, NULL);
        gtk_check_button_set_active(GTK_CHECK_BUTTON(toggle), enabled);
        GtkWidget *export = gtk_button_new_with_label("Export");
        GtkWidget *remove = gtk_button_new_with_label("Remove");
        char *timing_label = NULL;
        if (script_source) {
            timing_label = g_strdup(userscript_run_at(script_source) ==
                USERSCRIPT_RUN_AT_DOCUMENT_START ? "Document start" : "Document end");
        } else {
            timing_label = g_strdup("Unavailable");
        }
        GtkWidget *scope = gtk_label_new(match_label);
        if (match_tooltip)
            gtk_widget_set_tooltip_text(scope, match_tooltip);
        gtk_widget_set_valign(scope, GTK_ALIGN_CENTER);
        GtkWidget *timing = gtk_label_new(timing_label);
        gtk_widget_set_tooltip_text(timing,
            "WebKitGTK injection timing from userscript @run-at metadata");
        gtk_widget_set_valign(timing, GTK_ALIGN_CENTER);
        GtkWidget *compatibility = gtk_label_new(
            compatibility_warning ? compatibility_warning : "Supported metadata");
        gtk_widget_set_valign(compatibility, GTK_ALIGN_CENTER);
        if (compatibility_warning) {
            gtk_widget_add_css_class(compatibility, "warning");
            gtk_widget_set_tooltip_text(compatibility,
                "This lightweight runner does not implement GM_* APIs or remote @require loading. The script may not work as intended.");
        }
        g_free(script_path);
        g_free(script_source);
        g_free(script_title);
        g_free(script_version);
        g_free(script_description);
        g_free(compatibility_warning);
        g_free(display_label);
        g_free(match_label);
        g_free(match_tooltip);
        g_free(timing_label);
        UserScriptAction *toggle_action = g_new0(UserScriptAction, 1);
        toggle_action->browser = browser;
        toggle_action->filename = g_strdup(name);
        g_signal_connect_data(toggle, "toggled", G_CALLBACK(user_script_toggle),
                              toggle_action, user_script_action_free, 0);
        UserScriptAction *export_action = g_new0(UserScriptAction, 1);
        export_action->browser = browser;
        export_action->filename = g_strdup(name);
        g_signal_connect_data(export, "clicked", G_CALLBACK(user_script_export),
                              export_action, user_script_action_free, 0);
        UserScriptAction *remove_action = g_new0(UserScriptAction, 1);
        remove_action->browser = browser;
        remove_action->filename = g_strdup(name);
        g_signal_connect_data(remove, "clicked", G_CALLBACK(user_script_remove),
                              remove_action, user_script_action_free, 0);
        g_object_set_data(G_OBJECT(remove), "script-row", row);
        gtk_widget_set_hexpand(toggle, TRUE);
        gtk_box_append(GTK_BOX(row), toggle);
        gtk_box_append(GTK_BOX(row), scope);
        gtk_box_append(GTK_BOX(row), timing);
        gtk_box_append(GTK_BOX(row), compatibility);
        gtk_box_append(GTK_BOX(row), export);
        gtk_box_append(GTK_BOX(row), remove);
        gtk_list_box_append(GTK_LIST_BOX(list), row);
    }
    if (dir) g_dir_close(dir);
    GtkWidget *import = gtk_button_new_with_label("Import userscript…");
    g_signal_connect(import, "clicked", G_CALLBACK(import_userscript_clicked), browser);
    gtk_box_append(GTK_BOX(box), import);
    gtk_window_present(GTK_WINDOW(window));
}

static void import_userscript_clicked(GtkButton *button, Browser *browser) {
    (void)button;
    GtkFileDialog *dialog = gtk_file_dialog_new();
    gtk_file_dialog_set_title(dialog, "Import JavaScript userscript");
    gtk_file_dialog_open(dialog, GTK_WINDOW(browser->window), NULL, userscript_imported, browser);
}

static void show_filter_manager(GtkButton *button, Browser *browser) {
    (void)button;
    if (browser->profile->filters_window) {
        gtk_window_present(GTK_WINDOW(browser->profile->filters_window));
        return;
    }
    GtkWidget *window = gtk_window_new();
    browser->profile->filters_window = window;
    g_object_add_weak_pointer(G_OBJECT(window), (gpointer *)&browser->profile->filters_window);
    gtk_window_set_title(GTK_WINDOW(window), "Content filters");
    gtk_window_set_default_size(GTK_WINDOW(window), 560, 420);
    gtk_window_set_transient_for(GTK_WINDOW(window), GTK_WINDOW(browser->window));
    gtk_window_set_destroy_with_parent(GTK_WINDOW(window), TRUE);
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 10);
    gtk_widget_set_margin_start(box, 16);
    gtk_widget_set_margin_end(box, 16);
    gtk_widget_set_margin_top(box, 16);
    gtk_widget_set_margin_bottom(box, 16);
    gtk_window_set_child(GTK_WINDOW(window), box);
    GtkWidget *description = gtk_label_new(
        "Import local ABP-style .txt lists. Supported rules: ||domain^ and "
        "||domain^$third-party. Exceptions, cosmetic rules, and other options "
        "are skipped. Imported lists are saved and reloaded at startup.");
    gtk_label_set_wrap(GTK_LABEL(description), TRUE);
    gtk_label_set_xalign(GTK_LABEL(description), 0.0f);
    gtk_box_append(GTK_BOX(box), description);
    GtkWidget *list = gtk_list_box_new();
    gtk_list_box_set_selection_mode(GTK_LIST_BOX(list), GTK_SELECTION_NONE);
    gtk_widget_set_vexpand(list, TRUE);
    gtk_box_append(GTK_BOX(box), list);
    for (guint i = 0; browser->filter_entries && i < browser->filter_entries->len; i++) {
        ImportedFilter *entry = g_ptr_array_index(browser->filter_entries, i);
        GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
        g_clear_object(&entry->row);
        entry->row = g_object_ref_sink(gtk_list_box_row_new());
        gtk_list_box_row_set_child(GTK_LIST_BOX_ROW(entry->row), row);
        GtkWidget *toggle = gtk_check_button_new_with_label(entry->name);
        gtk_check_button_set_active(GTK_CHECK_BUTTON(toggle), entry->enabled);
        g_object_set_data(G_OBJECT(toggle), "browser", browser);
        g_signal_connect(toggle, "toggled", G_CALLBACK(filter_toggle_changed), entry);
        GtkWidget *detail = gtk_label_new(NULL);
        char *summary = g_strdup_printf("%u rules · %u skipped", entry->accepted, entry->skipped);
        gtk_label_set_text(GTK_LABEL(detail), summary);
        g_free(summary);
        gtk_widget_set_hexpand(detail, TRUE);
        gtk_widget_set_halign(detail, GTK_ALIGN_END);
        GtkWidget *remove = gtk_button_new_with_label("Remove");
        g_object_set_data(G_OBJECT(remove), "browser", browser);
        g_object_set_data(G_OBJECT(remove), "filter-entry", entry);
        g_signal_connect(remove, "clicked", G_CALLBACK(remove_filter_clicked), NULL);
        gtk_box_append(GTK_BOX(row), toggle);
        gtk_box_append(GTK_BOX(row), detail);
        gtk_box_append(GTK_BOX(row), remove);
        gtk_list_box_append(GTK_LIST_BOX(list), entry->row);
    }
    GtkWidget *import = gtk_button_new_with_label("Import local .txt list");
    gtk_box_append(GTK_BOX(box), import);
    GtkWidget *remote_row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    GtkWidget *remote_url = gtk_entry_new();
    gtk_entry_set_placeholder_text(GTK_ENTRY(remote_url), "https://example.org/filters.txt");
    gtk_widget_set_hexpand(remote_url, TRUE);
    g_object_set_data(G_OBJECT(remote_url), "browser", browser);
    GtkWidget *remote_add = gtk_button_new_with_label("Add URL");
    gtk_box_append(GTK_BOX(remote_row), remote_url);
    gtk_box_append(GTK_BOX(remote_row), remote_add);
    gtk_box_append(GTK_BOX(box), remote_row);
    g_signal_connect(remote_add, "clicked",
                     G_CALLBACK(add_remote_filter_clicked), remote_url);
    g_signal_connect(import, "clicked",
                     G_CALLBACK(import_filter_clicked), browser);
    gtk_window_present(GTK_WINDOW(window));
}

static void load_imported_filter_lists(Browser *browser) {
    GDir *directory = g_dir_open(browser->filter_lists_path, 0, NULL);
    if (!directory) return;
    const char *entry;
    while ((entry = g_dir_read_name(directory)) != NULL) {
        if (!g_str_has_suffix(entry, ".txt")) continue;
        char *path = g_build_filename(browser->filter_lists_path, entry, NULL);
        char *path_hash = g_compute_checksum_for_string(G_CHECKSUM_SHA256, path, -1);
        char *filter_id = g_strdup_printf("abp-%s", path_hash);
        char *url = g_key_file_get_string(browser->state, "filter-sources",
                                          filter_id, NULL);
        if (url) {
            fetch_remote_filter_list(browser, url);
            g_free(url);
        } else {
            compile_filter_file(browser, path, entry);
        }
        g_free(filter_id);
        g_free(path_hash);
        g_free(path);
    }
    g_dir_close(directory);
}

static void initialize_filter_engine(Browser *browser) {
    char *path = g_build_filename(browser->data_dir,
                                  "compiled-filters", NULL);
    browser->filter_store = webkit_user_content_filter_store_new(path);
    GBytes *bytes = g_bytes_new_static(builtin_filter_json,
                                       strlen(builtin_filter_json));
    webkit_user_content_filter_store_save(browser->filter_store,
        "builtin-tracking-protection", bytes, NULL, filter_saved, browser);
    g_bytes_unref(bytes);
    g_free(path);
    load_imported_filter_lists(browser);
}

static void read_preferences(Browser *browser) {
    g_free(browser->search_engine);
    g_free(browser->homepage);
    g_free(browser->startup_mode);
    browser->search_engine = address_engine(browser->state);
    browser->allow_popups = g_key_file_get_boolean(browser->state, "settings", "allow-popups", NULL);
    browser->homepage = g_key_file_get_string(browser->state, "settings", "homepage", NULL);
    if (!browser->homepage) browser->homepage = g_strdup("");
    browser->use_homepage_new_tabs = g_key_file_get_boolean(browser->state,
        "settings", "homepage-new-tabs", NULL);
    browser->startup_mode = g_key_file_get_string(browser->state, "settings", "startup-mode", NULL);
    if (!browser->startup_mode) browser->startup_mode = g_strdup("restore");
    shortcuts_load(&browser->shortcuts, browser->state);
    preferences_appearance(browser->state);
}

static void apply_window_preferences(Browser *browser) {
    if (omnibox_visible(&browser->omnibox)) omnibox_hide(&browser->omnibox);
    read_preferences(browser);
    refresh_view_preferences(browser);
    for (guint i = 0; i < G_N_ELEMENTS(browser->layout_items); i++) {
        GtkWidget *item = browser->layout_items[i];
        const char *key = g_object_get_data(G_OBJECT(item), "flag");
        gtk_check_button_set_active(GTK_CHECK_BUTTON(item),
            g_key_file_get_boolean(browser->state, "settings", key, NULL));
    }
    set_layout(browser, g_key_file_get_boolean(browser->state, "settings", "tabs-on-top", NULL));
}

static void preferences_applied(gpointer data) {
    Browser *browser = data;
    GPtrArray *windows = browser->profile->windows;
    for (guint i = 0; i < windows->len; i++) {
        Browser *other = g_ptr_array_index(windows, i);
        if (!other->closing) apply_window_preferences(other);
    }
    save_session(browser);
    gtk_label_set_text(GTK_LABEL(browser->status), "Settings saved");
}

static void show_browser_settings(GtkButton *button, Browser *browser) {
    (void)button;
    GPtrArray *windows = browser->profile->windows;
    for (guint i = 0; i < windows->len; i++) {
        Browser *other = g_ptr_array_index(windows, i);
        if (!other->closing && other->preferences) {
            gtk_window_present(other->preferences);
            return;
        }
    }
    if (omnibox_visible(&browser->omnibox)) omnibox_hide(&browser->omnibox);
    browser->preferences = preferences_show(GTK_WINDOW(browser->window), browser->state,
                                            preferences_applied, browser);
    g_object_add_weak_pointer(G_OBJECT(browser->preferences), (gpointer *)&browser->preferences);
}

typedef struct {
    Browser *browser;
    GtkWidget *window;
    GtkWidget *list;
} ExtensionManager;

typedef struct {
    ExtensionManager *manager;
    char *extension_id;
} ExtensionRow;

static void extension_manager_refresh(ExtensionManager *manager);

static void extension_row_free(gpointer data) {
    ExtensionRow *row = data;
    if (!row) return;
    g_free(row->extension_id);
    g_free(row);
}

static void extension_enabled_toggled(GtkCheckButton *button, gpointer user_data) {
    ExtensionRow *row = user_data;
    Browser *browser = row->manager->browser;
    g_key_file_set_boolean(browser->state, "extensions", row->extension_id,
                           gtk_check_button_get_active(button));
    g_key_file_save_to_file(browser->state, browser->state_path, NULL);
    if (!gtk_check_button_get_active(button) && browser->extension_backgrounds)
        g_hash_table_remove(browser->extension_backgrounds, row->extension_id);
    gtk_label_set_text(GTK_LABEL(browser->status),
        gtk_check_button_get_active(button)
            ? "Extension enabled. Reload matching pages to apply its content scripts."
            : "Extension disabled. Reload pages to remove its content scripts.");
}


static void extension_show_error(GtkWindow *parent, const char *message) {
    GtkWidget *window = gtk_window_new();
    gtk_window_set_title(GTK_WINDOW(window), "Extension error");
    gtk_window_set_transient_for(GTK_WINDOW(window), parent);
    gtk_window_set_destroy_with_parent(GTK_WINDOW(window), TRUE);
    gtk_window_set_modal(GTK_WINDOW(window), TRUE);
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 12);
    gtk_widget_set_margin_top(box, 16);
    gtk_widget_set_margin_bottom(box, 16);
    gtk_widget_set_margin_start(box, 16);
    gtk_widget_set_margin_end(box, 16);
    GtkWidget *label = gtk_label_new(message);
    gtk_label_set_wrap(GTK_LABEL(label), TRUE);
    gtk_box_append(GTK_BOX(box), label);
    GtkWidget *close = gtk_button_new_with_label("Close");
    gtk_box_append(GTK_BOX(box), close);
    g_signal_connect_swapped(close, "clicked", G_CALLBACK(gtk_window_destroy), window);
    gtk_window_set_child(GTK_WINDOW(window), box);
    gtk_window_present(GTK_WINDOW(window));
}


static char *extension_popup_path(Browser *browser, const char *extension_id) {
    char *path = g_build_filename(browser->extensions_path, extension_id,
                                  "manifest.json", NULL);
    JsonParser *parser = json_parser_new();
    char *popup = NULL;
    if (json_parser_load_from_file(parser, path, NULL) &&
        JSON_NODE_HOLDS_OBJECT(json_parser_get_root(parser))) {
        JsonObject *manifest = json_node_get_object(json_parser_get_root(parser));
        const char *sections[] = {"action", "browser_action"};
        for (guint i = 0; i < G_N_ELEMENTS(sections) && !popup; i++) {
            JsonNode *section_node = json_object_get_member(manifest, sections[i]);
            if (!section_node || !JSON_NODE_HOLDS_OBJECT(section_node)) continue;
            JsonObject *section = json_node_get_object(section_node);
            JsonNode *popup_node = json_object_get_member(section, "default_popup");
            if (popup_node && JSON_NODE_HOLDS_VALUE(popup_node) &&
                json_node_get_value_type(popup_node) == G_TYPE_STRING)
                popup = g_strdup(json_node_get_string(popup_node));
        }
    }
    g_object_unref(parser);
    g_free(path);
    return popup;
}

static gboolean extension_manifest_has_permission(JsonObject *manifest,
                                                    const char *wanted) {
    JsonNode *permissions_node = json_object_get_member(manifest, "permissions");
    if (!permissions_node || !JSON_NODE_HOLDS_ARRAY(permissions_node)) return FALSE;
    JsonArray *permissions = json_node_get_array(permissions_node);
    for (guint i = 0; i < json_array_get_length(permissions); i++) {
        JsonNode *item = json_array_get_element(permissions, i);
        if (JSON_NODE_HOLDS_VALUE(item) &&
            json_node_get_value_type(item) == G_TYPE_STRING &&
            g_strcmp0(json_node_get_string(item), wanted) == 0) return TRUE;
    }
    return FALSE;
}

static void extension_popup_clicked(GtkButton *button, gpointer user_data) {
    (void)button;
    ExtensionRow *row = user_data;
    Browser *browser = row->manager->browser;
    gboolean enabled = !g_key_file_has_key(browser->state, "extensions",
        row->extension_id, NULL) ||
        g_key_file_get_boolean(browser->state, "extensions",
                               row->extension_id, NULL);
    if (!enabled) {
        extension_show_error(GTK_WINDOW(row->manager->window),
                             "Enable this extension before opening its popup.");
        return;
    }
    char *popup_path = extension_popup_path(browser, row->extension_id);
    if (!popup_path || !*popup_path) {
        g_free(popup_path);
        return;
    }
    char *extension_root = g_build_filename(browser->extensions_path,
                                             row->extension_id, NULL);
    char *html = extension_load_resource(extension_root, popup_path);
    char *popup_file = g_build_filename(extension_root, popup_path, NULL);
    char *base_uri = g_filename_to_uri(popup_file, NULL, NULL);
    if (!html || !base_uri) {
        extension_show_error(GTK_WINDOW(row->manager->window),
                             "The extension popup could not be loaded. Check its path and file size.");
        g_free(html);
        g_free(base_uri);
        g_free(popup_file);
        g_free(extension_root);
        g_free(popup_path);
        return;
    }

    char *manifest_path = g_build_filename(extension_root, "manifest.json", NULL);
    JsonParser *parser = json_parser_new();
    if (!json_parser_load_from_file(parser, manifest_path, NULL) ||
        !JSON_NODE_HOLDS_OBJECT(json_parser_get_root(parser))) {
        extension_show_error(GTK_WINDOW(row->manager->window),
                             "The extension manifest could not be read.");
        g_object_unref(parser);
        g_free(manifest_path);
        g_free(html);
        g_free(base_uri);
        g_free(popup_file);
        g_free(extension_root);
        g_free(popup_path);
        return;
    }
    JsonObject *manifest = json_node_get_object(json_parser_get_root(parser));
    gboolean storage_permission = extension_manifest_has_permission(manifest, "storage");
    gboolean tabs_permission = extension_manifest_has_permission(manifest, "tabs");
    JsonGenerator *generator = json_generator_new();
    json_generator_set_root(generator, json_parser_get_root(parser));
    char *manifest_json = json_generator_to_data(generator, NULL);
    char *bootstrap = extension_runtime_bootstrap(row->extension_id, manifest_json);

    WebKitUserContentManager *content_manager = webkit_user_content_manager_new();
    WebKitWebView *view = WEBKIT_WEB_VIEW(g_object_new(WEBKIT_TYPE_WEB_VIEW,
        "user-content-manager", content_manager,
        "network-session", browser->network_session, NULL));
    g_object_set_data(G_OBJECT(content_manager), "browser-view", view);
    register_extension_bridge(browser, content_manager, row->extension_id,
                              storage_permission, tabs_permission);
    const char *file_matches[] = {"file:///*", NULL};
    WebKitUserScript *runtime_script = webkit_user_script_new_for_world(
        bootstrap, WEBKIT_USER_CONTENT_INJECT_TOP_FRAME,
        WEBKIT_USER_SCRIPT_INJECT_AT_DOCUMENT_START, row->extension_id,
        file_matches, NULL);
    webkit_user_content_manager_add_script(content_manager, runtime_script);
    webkit_user_script_unref(runtime_script);
    g_object_unref(content_manager);

    GtkWidget *window = gtk_window_new();
    gtk_window_set_title(GTK_WINDOW(window), "Extension popup");
    gtk_window_set_default_size(GTK_WINDOW(window), 420, 600);
    gtk_window_set_transient_for(GTK_WINDOW(window), GTK_WINDOW(row->manager->window));
    gtk_window_set_destroy_with_parent(GTK_WINDOW(window), TRUE);
    gtk_window_set_child(GTK_WINDOW(window), GTK_WIDGET(view));
    gtk_window_present(GTK_WINDOW(window));
    webkit_web_view_load_html(view, html, base_uri);

    g_free(bootstrap);
    g_free(manifest_json);
    g_object_unref(generator);
    g_object_unref(parser);
    g_free(manifest_path);
    g_free(html);
    g_free(base_uri);
    g_free(popup_file);
    g_free(extension_root);
    g_free(popup_path);
}

static void extension_remove_clicked(GtkButton *button, gpointer user_data) {
    (void)button;
    ExtensionRow *row = user_data;
    GError *error = NULL;
    if (!browser_extension_uninstall(row->manager->browser->extensions_path,
                                     row->extension_id, &error)) {
        char *message = g_strdup_printf("Could not remove extension: %s",
            error ? error->message : "Unknown error");
        extension_show_error(GTK_WINDOW(row->manager->window), message);
        g_free(message);
        g_clear_error(&error);
        return;
    }
    if (row->manager->browser->extension_backgrounds)
        g_hash_table_remove(row->manager->browser->extension_backgrounds,
                            row->extension_id);
    g_key_file_remove_key(row->manager->browser->state, "extensions",
                          row->extension_id, NULL);
    g_key_file_save_to_file(row->manager->browser->state,
                            row->manager->browser->state_path, NULL);
    extension_manager_refresh(row->manager);
    gtk_label_set_text(GTK_LABEL(row->manager->browser->status),
                       "Extension removed");
}

static void extension_install_response(GObject *source, GAsyncResult *result,
                                       gpointer user_data) {
    g_autoptr(GtkWidget) parent = user_data;
    ExtensionManager *manager = g_object_get_data(G_OBJECT(parent), "extension-manager");
    GError *error = NULL;
    GFile *folder = gtk_file_dialog_select_folder_finish(
        GTK_FILE_DIALOG(source), result, &error);
    if (!manager || !gtk_widget_get_visible(parent) || manager->browser->closing) {
        g_clear_object(&folder);
        g_clear_error(&error);
        return;
    }
    if (folder) {
        char *path = g_file_get_path(folder);
        char *id = path ? browser_extension_install_directory(
            path, manager->browser->extensions_path, &error) : NULL;
        if (id) {
            g_key_file_set_boolean(manager->browser->state, "extensions", id, FALSE);
            g_key_file_save_to_file(manager->browser->state,
                                    manager->browser->state_path, NULL);
            gtk_label_set_text(GTK_LABEL(manager->browser->status),
                "Extension installed disabled. Review its requested permissions before enabling it.");
            g_free(id);
            extension_manager_refresh(manager);
        }
        g_free(path);
        g_object_unref(folder);
    }
    if (error) {
        char *message = g_strdup_printf("Could not install extension: %s", error->message);
        extension_show_error(GTK_WINDOW(manager->window), message);
        g_free(message);
        g_clear_error(&error);
    }
}


static void extension_zip_install_response(GObject *source, GAsyncResult *result,
                                           gpointer user_data) {
    g_autoptr(GtkWidget) parent = user_data;
    ExtensionManager *manager = g_object_get_data(G_OBJECT(parent), "extension-manager");
    GError *error = NULL;
    GFile *file = gtk_file_dialog_open_finish(GTK_FILE_DIALOG(source), result, &error);
    if (!manager || !gtk_widget_get_visible(parent) || manager->browser->closing) {
        g_clear_object(&file);
        g_clear_error(&error);
        return;
    }
    if (file) {
        char *path = g_file_get_path(file);
        if (!path || !g_str_has_suffix(path, ".zip")) {
            extension_show_error(GTK_WINDOW(manager->window),
                "Only ZIP archives are accepted. CRX files require signature verification and are not accepted yet.");
        } else {
            char *id = browser_extension_install_zip(path,
                manager->browser->extensions_path, &error);
            if (id) {
                g_key_file_set_boolean(manager->browser->state, "extensions", id, FALSE);
                g_key_file_save_to_file(manager->browser->state,
                                        manager->browser->state_path, NULL);
                gtk_label_set_text(GTK_LABEL(manager->browser->status),
                    "ZIP extension installed disabled. Review its requested permissions before enabling it.");
                g_free(id);
                extension_manager_refresh(manager);
            }
        }
        g_free(path);
        g_object_unref(file);
    }
    if (error) {
        char *message = g_strdup_printf("Could not install ZIP extension: %s",
                                         error->message);
        extension_show_error(GTK_WINDOW(manager->window), message);
        g_free(message);
        g_clear_error(&error);
    }
}

static void extension_install_zip_clicked(GtkButton *button, gpointer user_data) {
    (void)button;
    ExtensionManager *manager = user_data;
    GtkFileDialog *dialog = gtk_file_dialog_new();
    gtk_file_dialog_set_title(dialog, "Choose an extension ZIP archive");
    gtk_file_dialog_open(dialog, GTK_WINDOW(manager->window), NULL,
                         extension_zip_install_response, g_object_ref(manager->window));
    g_object_unref(dialog);
}

static void extension_install_clicked(GtkButton *button, gpointer user_data) {
    (void)button;
    ExtensionManager *manager = user_data;
    GtkFileDialog *dialog = gtk_file_dialog_new();
    gtk_file_dialog_set_title(dialog, "Choose an unpacked extension folder");
    gtk_file_dialog_select_folder(dialog, GTK_WINDOW(manager->window), NULL,
                                  extension_install_response, g_object_ref(manager->window));
    g_object_unref(dialog);
}

static void extension_manager_refresh(ExtensionManager *manager) {
    GtkWidget *child;
    while ((child = gtk_widget_get_first_child(manager->list)))
        gtk_box_remove(GTK_BOX(manager->list), child);

    GDir *directory = g_dir_open(manager->browser->extensions_path, 0, NULL);
    const char *name;
    guint count = 0;
    while (directory && (name = g_dir_read_name(directory))) {
        if (strlen(name) != 32) continue;
        char *manifest_path = g_build_filename(manager->browser->extensions_path,
                                               name, "manifest.json", NULL);
        char *contents = NULL;
        gsize length = 0;
        if (!g_file_get_contents(manifest_path, &contents, &length, NULL)) {
            g_free(manifest_path);
            continue;
        }
        BrowserExtensionManifest *manifest =
            browser_extension_manifest_parse(contents, (gssize)length, NULL);
        g_free(contents);
        g_free(manifest_path);
        if (!manifest) continue;

        GtkWidget *row_box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
        GtkWidget *enabled = gtk_check_button_new_with_label(manifest->name);
        gboolean active = !g_key_file_has_key(manager->browser->state,
            "extensions", name, NULL) ||
            g_key_file_get_boolean(manager->browser->state, "extensions", name, NULL);
        gtk_check_button_set_active(GTK_CHECK_BUTTON(enabled), active);
        gtk_widget_set_hexpand(enabled, TRUE);

        ExtensionRow *row = g_new0(ExtensionRow, 1);
        row->manager = manager;
        row->extension_id = g_strdup(name);
        g_object_set_data_full(G_OBJECT(enabled), "extension-row", row,
                               extension_row_free);
        g_signal_connect(enabled, "toggled",
                         G_CALLBACK(extension_enabled_toggled), row);

        char *permission_text = g_strjoinv(", ", manifest->permissions);
        char *host_text = g_strjoinv(", ", manifest->host_permissions);
        char *details_text = g_strdup_printf("v%s · permissions: %s · sites: %s",
            manifest->version ? manifest->version : "?",
            permission_text && *permission_text ? permission_text : "none",
            host_text && *host_text ? host_text : "none");
        GtkWidget *details = gtk_label_new(details_text);
        gtk_label_set_ellipsize(GTK_LABEL(details), PANGO_ELLIPSIZE_END);
        gtk_widget_set_size_request(details, 180, -1);
        g_free(details_text);
        g_free(permission_text);
        g_free(host_text);
        gtk_widget_add_css_class(details, "dim-label");
        char *popup_path = extension_popup_path(manager->browser, name);
        if (popup_path && *popup_path) {
            GtkWidget *open_popup = gtk_button_new_with_label("Open popup");
            ExtensionRow *popup_row = g_new0(ExtensionRow, 1);
            popup_row->manager = manager;
            popup_row->extension_id = g_strdup(name);
            g_object_set_data_full(G_OBJECT(open_popup), "extension-row",
                                   popup_row, extension_row_free);
            g_signal_connect(open_popup, "clicked",
                             G_CALLBACK(extension_popup_clicked), popup_row);
            gtk_widget_set_sensitive(open_popup, active);
            gtk_box_append(GTK_BOX(row_box), open_popup);
        }
        g_free(popup_path);
        GtkWidget *remove = gtk_button_new_with_label("Remove");
        ExtensionRow *remove_row = g_new0(ExtensionRow, 1);
        remove_row->manager = manager;
        remove_row->extension_id = g_strdup(name);
        g_object_set_data_full(G_OBJECT(remove), "extension-row", remove_row,
                               extension_row_free);
        g_signal_connect(remove, "clicked",
                         G_CALLBACK(extension_remove_clicked), remove_row);

        gtk_box_append(GTK_BOX(row_box), enabled);
        gtk_box_append(GTK_BOX(row_box), details);
        gtk_box_append(GTK_BOX(row_box), remove);
        gtk_box_append(GTK_BOX(manager->list), row_box);
        browser_extension_manifest_free(manifest);
        count++;
    }
    if (directory) g_dir_close(directory);
    if (count == 0) {
        GtkWidget *empty = gtk_label_new(
            "No extensions installed. Install an unpacked extension folder to begin.");
        gtk_label_set_wrap(GTK_LABEL(empty), TRUE);
        gtk_box_append(GTK_BOX(manager->list), empty);
    }
}

static void show_extension_manager(GtkButton *button, Browser *browser) {
    (void)button;
    GtkWidget *window = gtk_window_new();
    gtk_window_set_title(GTK_WINDOW(window), "Extensions");
    gtk_window_set_default_size(GTK_WINDOW(window), 520, 440);
    gtk_window_set_transient_for(GTK_WINDOW(window), GTK_WINDOW(browser->window));
    gtk_window_set_destroy_with_parent(GTK_WINDOW(window), TRUE);
    GtkWidget *root = gtk_box_new(GTK_ORIENTATION_VERTICAL, 10);
    gtk_widget_set_margin_top(root, 12);
    gtk_widget_set_margin_bottom(root, 12);
    gtk_widget_set_margin_start(root, 12);
    gtk_widget_set_margin_end(root, 12);
    gtk_window_set_child(GTK_WINDOW(window), root);

    GtkWidget *note = gtk_label_new(
        "Unpacked extensions only. Enabled content scripts, supported background scripts and popup pages run in isolated extension contexts. Review permissions before enabling. MV3 service workers and store installation are not supported yet.");
    gtk_label_set_wrap(GTK_LABEL(note), TRUE);
    gtk_label_set_xalign(GTK_LABEL(note), 0.0f);
    gtk_box_append(GTK_BOX(root), note);

    GtkWidget *list = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    gtk_box_append(GTK_BOX(root), list);
    ExtensionManager *manager = g_new0(ExtensionManager, 1);
    manager->browser = browser;
    manager->window = window;
    manager->list = list;
    g_object_set_data_full(G_OBJECT(window), "extension-manager", manager, g_free);
    extension_manager_refresh(manager);

    GtkWidget *install = gtk_button_new_with_label("Install unpacked extension…");
    gtk_box_append(GTK_BOX(root), install);
    g_signal_connect(install, "clicked",
                     G_CALLBACK(extension_install_clicked), manager);
    GtkWidget *install_zip = gtk_button_new_with_label("Install extension ZIP…");
    gtk_box_append(GTK_BOX(root), install_zip);
    g_signal_connect(install_zip, "clicked",
                     G_CALLBACK(extension_install_zip_clicked), manager);
    gtk_window_present(GTK_WINDOW(window));
}

static void toggle_sidebar(GtkButton *button, Browser *browser) {
    (void)button;
    browser->folded = !browser->folded;
    gtk_widget_set_visible(browser->controls, !browser->folded);
    gtk_widget_set_visible(browser->unfold, browser->folded);
    gtk_widget_set_visible(browser->edge, !browser->folded && !browser->top && !browser->sidebar.icons_only);
    gtk_notebook_set_show_tabs(GTK_NOTEBOOK(browser->tabs), !browser->folded &&
        g_key_file_get_boolean(browser->state, "settings", "tabs-on-top", NULL));
}

static gboolean layout_flag(Browser *browser, const char *key) {
    return g_key_file_get_boolean(browser->state, "settings", key, NULL);
}

static int sidebar_width(Browser *browser) {
    int saved = g_key_file_get_integer(browser->state, "settings", "sidebar-width", NULL);
    return saved <= 0 ? 208 : CLAMP(saved, 180, 420);
}

static void set_layout(Browser *browser, gboolean top) {
    browser->folded = FALSE;
    browser->top = top;
    gtk_button_set_label(GTK_BUTTON(browser->switch_layout), top
        ? "Show tabs in the sidebar" : "Show tabs across the top");
    gboolean icons = !top && layout_flag(browser, "icons-only");
    gboolean right = !top && layout_flag(browser, "sidebar-right");
    gboolean address = !icons && layout_flag(browser, "show-address");
    gtk_widget_set_visible(browser->controls, TRUE);
    gtk_widget_set_visible(browser->unfold, FALSE);
    gtk_widget_set_halign(browser->unfold, right ? GTK_ALIGN_END : GTK_ALIGN_START);
    gtk_orientable_set_orientation(GTK_ORIENTABLE(browser->layout),
        top ? GTK_ORIENTATION_VERTICAL : GTK_ORIENTATION_HORIZONTAL);
    gtk_orientable_set_orientation(GTK_ORIENTABLE(browser->controls),
        top ? GTK_ORIENTATION_HORIZONTAL : GTK_ORIENTATION_VERTICAL);
    gtk_orientable_set_orientation(GTK_ORIENTABLE(browser->nav),
        icons ? GTK_ORIENTATION_VERTICAL : GTK_ORIENTATION_HORIZONTAL);
    gtk_widget_set_visible(browser->edge, !top && !icons);
    if (browser->root) {
        GtkBox *layout = GTK_BOX(browser->layout);
        gtk_box_reorder_child_after(layout, right ? browser->root : browser->controls, NULL);
        gtk_box_reorder_child_after(layout, browser->edge, right ? browser->root : browser->controls);
    }
    gtk_widget_set_size_request(browser->controls, top ? -1 : icons ? 42 : sidebar_width(browser), -1);
    gtk_widget_set_hexpand(browser->controls, top);
    gtk_widget_set_vexpand(browser->controls, !top);
    gtk_widget_set_margin_start(browser->controls, icons ? 5 : 9);
    gtk_widget_set_margin_end(browser->controls, icons ? 5 : 9);
    gtk_widget_set_visible(browser->address, address);
    gtk_widget_set_visible(browser->search, !address);
    gtk_widget_set_visible(browser->top_add, top);
    gtk_widget_set_visible(browser->sidebar.scroll, !top);
    gtk_widget_set_visible(browser->tabs, top);
    gtk_widget_set_hexpand(browser->tabs, top);
    gtk_notebook_set_show_tabs(GTK_NOTEBOOK(browser->tabs), top);
    gtk_widget_set_visible(browser->side_add_text, !icons);
    gtk_widget_set_halign(gtk_button_get_child(GTK_BUTTON(browser->side_add)),
                          icons ? GTK_ALIGN_CENTER : GTK_ALIGN_START);
    if (browser->sidebar.icons_only != icons) {
        browser->sidebar.icons_only = icons;
        tab_sidebar_refresh(&browser->sidebar);
    }
    browser->space_panel.compact = icons;
    space_panel_update(&browser->space_panel);
    if (!top && current_tab(browser)) tab_sidebar_select(&browser->sidebar, current_tab(browser)->page);
}

static void resize_start(GtkGestureDrag *gesture, double x, double y, Browser *browser) {
    (void)gesture;
    (void)x;
    (void)y;
    browser->resize_start = gtk_widget_get_width(browser->controls);
    browser->resize_width = browser->resize_start;
}

static void resize_update(GtkGestureDrag *gesture, double x, double y, Browser *browser) {
    (void)gesture;
    (void)y;
    int width = browser->resize_start + (int)(layout_flag(browser, "sidebar-right") ? -x : x);
    browser->resize_width = CLAMP(width, 180, 420);
    gtk_widget_set_size_request(browser->controls, browser->resize_width, -1);
}

static void resize_end(GtkGestureDrag *gesture, double x, double y, Browser *browser) {
    (void)gesture;
    (void)x;
    (void)y;
    g_key_file_set_integer(browser->state, "settings", "sidebar-width", browser->resize_width);
    save_session(browser);
}

static void change_layout_flag(GtkCheckButton *button, Browser *browser) {
    const char *key = g_object_get_data(G_OBJECT(button), "flag");
    g_key_file_set_boolean(browser->state, "settings", key, gtk_check_button_get_active(button));
    set_layout(browser, browser->top);
    save_session(browser);
}

static void toggle_layout(GtkButton *button, Browser *browser) {
    (void)button;
    gboolean top = !g_key_file_get_boolean(browser->state, "settings", "tabs-on-top", NULL);
    set_layout(browser, top);
    g_key_file_set_boolean(browser->state, "settings", "tabs-on-top", top);
    save_session(browser);
}

static void pin_current(GtkButton *button, Browser *browser) {
    BrowserTab *tab = current_tab(browser);
    if (tab) toggle_pin_tab(button, tab->page);
}

static GtkWidget *action_button(Browser *browser, const char *icon, const char *label,
                                GCallback callback) {
    GtkWidget *button = icon ? gtk_button_new_from_icon_name(icon)
                             : gtk_button_new_with_label(label);
    gtk_widget_add_css_class(button, "flat");
    if (icon)
        gtk_widget_set_tooltip_text(button, label);
    else
        gtk_label_set_xalign(GTK_LABEL(gtk_button_get_child(GTK_BUTTON(button))), 0);
    g_signal_connect(button, "clicked", callback, browser);
    return button;
}

static void show_spaces(GtkButton *button, Browser *browser) {
    (void)button;
    space_panel_manage(&browser->space_panel);
}

static GtkWidget *browser_menu(Browser *browser, gboolean top) {
    GtkWidget *menu = gtk_menu_button_new();
    gtk_menu_button_set_icon_name(GTK_MENU_BUTTON(menu), "open-menu-symbolic");
    gtk_menu_button_set_has_frame(GTK_MENU_BUTTON(menu), FALSE);
    gtk_widget_set_tooltip_text(menu, "Browser menu");
    GtkWidget *popover = gtk_popover_new();
    gtk_menu_button_set_popover(GTK_MENU_BUTTON(menu), popover);
    GtkWidget *scroll = gtk_scrolled_window_new();
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroll),
                                   GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_max_content_height(GTK_SCROLLED_WINDOW(scroll), 460);
    gtk_scrolled_window_set_propagate_natural_height(GTK_SCROLLED_WINDOW(scroll), TRUE);
    gtk_popover_set_child(GTK_POPOVER(popover), scroll);
    GtkWidget *items = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll), items);

    const struct { const char *label; GCallback callback; } actions[] = {
        { "New window", G_CALLBACK(new_window) },
        { "Switch tab", G_CALLBACK(search_tabs) },
        { "Paste and go", G_CALLBACK(paste_and_go) },
        { "New private tab", G_CALLBACK(new_private_tab) },
        { "Duplicate tab", G_CALLBACK(duplicate_tab) },
        { "Reopen closed tab", G_CALLBACK(reopen_tab) },
        { "Pin or unpin tab", G_CALLBACK(pin_current) },
        { "Assign tab group", G_CALLBACK(show_tab_group_dialog) },
        { "Toggle split view", G_CALLBACK(split_toggle) },
        { "Add page to split view", G_CALLBACK(split_add) },
        { "Hide tab controls", G_CALLBACK(toggle_sidebar) },
        { top ? "Show tabs on the left" : "Show tabs across the top", G_CALLBACK(toggle_layout) },
        { NULL, NULL },
        { "Home", G_CALLBACK(go_home) },
        { "New tab appearance", G_CALLBACK(customize_home) },
        { "Bookmark this page", G_CALLBACK(add_bookmark) },
        { "Bookmarks", G_CALLBACK(show_bookmarks) },
        { "History", G_CALLBACK(show_history) },
        { "Downloads", G_CALLBACK(show_downloads) },
        { NULL, NULL },
        { "Reader mode", G_CALLBACK(open_reader) },
        { "Hide an element", G_CALLBACK(show_element_hider) },
        { "Review hidden elements", G_CALLBACK(show_hidden_elements) },
        { "Picture in picture", G_CALLBACK(request_pip) },
        { "Site permissions", G_CALLBACK(show_site_permissions) },
        { "Content filters", G_CALLBACK(show_filter_manager) },
        { NULL, NULL },
        { "Passwords", G_CALLBACK(show_password_manager) },
        { "Userscripts", G_CALLBACK(show_userscript_manager) },
        { "Extensions", G_CALLBACK(show_extension_manager) },
        { "Spaces", G_CALLBACK(show_spaces) },
        { "Profiles", G_CALLBACK(show_profile_manager) },
        { "Settings", G_CALLBACK(show_browser_settings) },
        { "Quit Search", G_CALLBACK(quit_browser) },
    };
    for (guint i = 0; i < G_N_ELEMENTS(actions); i++) {
        if (!actions[i].label) {
            gtk_box_append(GTK_BOX(items), gtk_separator_new(GTK_ORIENTATION_HORIZONTAL));
            continue;
        }
        GtkWidget *item = action_button(browser, NULL, actions[i].label, actions[i].callback);
        if (actions[i].callback == G_CALLBACK(toggle_layout)) browser->switch_layout = item;
        g_signal_connect_swapped(item, "clicked", G_CALLBACK(gtk_popover_popdown), popover);
        gtk_box_append(GTK_BOX(items), item);
    }
    gtk_box_append(GTK_BOX(items), gtk_separator_new(GTK_ORIENTATION_HORIZONTAL));
    const char *flags[] = {"show-address", "sidebar-right", "icons-only"};
    const char *labels[] = {"Always show address", "Sidebar on the right", "Icons only"};
    for (guint i = 0; i < G_N_ELEMENTS(flags); i++) {
        GtkWidget *item = gtk_check_button_new_with_label(labels[i]);
        browser->layout_items[i] = item;
        gtk_check_button_set_active(GTK_CHECK_BUTTON(item), layout_flag(browser, flags[i]));
        gtk_widget_set_margin_start(item, 8);
        gtk_widget_set_margin_top(item, 5);
        gtk_widget_set_margin_bottom(item, 5);
        g_object_set_data(G_OBJECT(item), "flag", (gpointer)flags[i]);
        g_signal_connect(item, "toggled", G_CALLBACK(change_layout_flag), browser);
        gtk_box_append(GTK_BOX(items), item);
    }
    return menu;
}

static void build_controls(Browser *browser) {
    gboolean top = g_key_file_get_boolean(browser->state, "settings", "tabs-on-top", NULL);
    GtkWidget *controls = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    browser->controls = controls;
    gtk_widget_add_css_class(browser->layout, "search-chrome");
    gtk_widget_set_margin_top(controls, 8);
    gtk_widget_set_margin_bottom(controls, 8);
    gtk_widget_set_margin_start(controls, 10);
    gtk_widget_set_margin_end(controls, 10);
    gtk_box_append(GTK_BOX(browser->layout), controls);
    browser->edge = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_widget_set_size_request(browser->edge, 4, -1);
    GtkWidget *line = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_add_css_class(line, "search-edge");
    gtk_widget_set_size_request(line, 1, -1);
    gtk_box_append(GTK_BOX(browser->edge), line);
    gtk_widget_set_cursor_from_name(browser->edge, "col-resize");
    GtkGesture *drag = gtk_gesture_drag_new();
    g_signal_connect(drag, "drag-begin", G_CALLBACK(resize_start), browser);
    g_signal_connect(drag, "drag-update", G_CALLBACK(resize_update), browser);
    g_signal_connect(drag, "drag-end", G_CALLBACK(resize_end), browser);
    gtk_widget_add_controller(browser->edge, GTK_EVENT_CONTROLLER(drag));
    gtk_box_append(GTK_BOX(browser->layout), browser->edge);

    GtkWidget *nav = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 2);
    browser->nav = nav;
    gtk_widget_add_css_class(nav, "nav");
    gtk_box_set_homogeneous(GTK_BOX(nav), TRUE);
    gtk_box_append(GTK_BOX(nav), action_button(browser, "go-previous-symbolic", "Back", G_CALLBACK(go_back)));
    gtk_box_append(GTK_BOX(nav), action_button(browser, "go-next-symbolic", "Forward", G_CALLBACK(go_forward)));
    gtk_box_append(GTK_BOX(nav), action_button(browser, "view-refresh-symbolic", "Reload", G_CALLBACK(reload_page)));
    browser->search = action_button(browser, "system-search-symbolic", "Search or enter address (Ctrl+L)", G_CALLBACK(edit_address));
    gtk_box_append(GTK_BOX(nav), browser->search);
    site_card_init(&browser->card, prepare_site_card, site_command, browser);
    gtk_box_append(GTK_BOX(nav), browser->card.button);
    gtk_box_append(GTK_BOX(nav), browser_menu(browser, top));
    gtk_box_append(GTK_BOX(controls), nav);

    browser->address = gtk_button_new();
    gtk_widget_set_hexpand(browser->address, TRUE);
    GtkWidget *location = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    browser->address_icon = gtk_image_new_from_icon_name("system-search-symbolic");
    browser->address_text = gtk_label_new("Search or enter address");
    gtk_label_set_ellipsize(GTK_LABEL(browser->address_text), PANGO_ELLIPSIZE_END);
    gtk_label_set_max_width_chars(GTK_LABEL(browser->address_text), 22);
    gtk_box_append(GTK_BOX(location), browser->address_icon);
    gtk_box_append(GTK_BOX(location), browser->address_text);
    gtk_button_set_child(GTK_BUTTON(browser->address), location);
    gtk_box_append(GTK_BOX(controls), browser->address);
    space_panel_init(&browser->space_panel, GTK_WINDOW(browser->window),
                     browser->spaces, browser->state, switch_space, remove_space, browser);
    gtk_box_append(GTK_BOX(controls), browser->tabs);
    browser->top_add = action_button(browser, "tab-new-symbolic", "New tab", G_CALLBACK(new_tab));
    gtk_box_append(GTK_BOX(controls), browser->top_add);
    GtkWidget *add = action_button(browser, "list-add-symbolic", "New tab (Ctrl+T)", G_CALLBACK(new_tab));
    browser->side_add = add;
    GtkWidget *add_box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 7);
    gtk_box_append(GTK_BOX(add_box), gtk_image_new_from_icon_name("list-add-symbolic"));
    browser->side_add_text = gtk_label_new("New tab");
    gtk_box_append(GTK_BOX(add_box), browser->side_add_text);
    gtk_button_set_child(GTK_BUTTON(add), add_box);
    gtk_widget_add_css_class(add, "dim-label");
    browser->sidebar.actions = &tab_actions;
    tab_sidebar_init(&browser->sidebar, GTK_NOTEBOOK(browser->tabs), add, G_CALLBACK(close_tab));
    gtk_box_append(GTK_BOX(controls), browser->sidebar.scroll);
    gtk_box_append(GTK_BOX(controls), browser->space_panel.button);
    set_layout(browser, top);
}

static void show_browser_window(Browser *browser, int slot) {
    g_ptr_array_add(browser->profile->windows, browser);
    browser->window = gtk_application_window_new(browser->app);
    gtk_window_set_default_size(GTK_WINDOW(browser->window), 1280, 820);
    gtk_window_set_title(GTK_WINDOW(browser->window), "Search");
    g_signal_connect(browser->window, "close-request", G_CALLBACK(window_close), browser);

    browser->layout = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    GtkWidget *overlay = gtk_overlay_new();
    gtk_window_set_child(GTK_WINDOW(browser->window), overlay);
    gtk_overlay_set_child(GTK_OVERLAY(overlay), browser->layout);
    browser->unfold = action_button(browser, "sidebar-show-symbolic", "Show tabs (Ctrl+S)",
                                    G_CALLBACK(toggle_sidebar));
    gtk_widget_set_halign(browser->unfold, GTK_ALIGN_START);
    gtk_widget_set_valign(browser->unfold, GTK_ALIGN_END);
    gtk_overlay_add_overlay(GTK_OVERLAY(overlay), browser->unfold);
    omnibox_init(&browser->omnibox, GTK_OVERLAY(overlay), browser->state,
                 lookup_suggestions, commit_suggestion, browser);
    browser->tabs = gtk_notebook_new();
    gtk_notebook_set_scrollable(GTK_NOTEBOOK(browser->tabs), TRUE);
    gtk_notebook_set_show_border(GTK_NOTEBOOK(browser->tabs), FALSE);
    gtk_widget_set_vexpand(browser->tabs, FALSE);
    build_controls(browser);
    GtkWidget *root = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_set_hexpand(root, TRUE);
    gtk_box_append(GTK_BOX(browser->layout), root);
    browser->root = root;
    set_layout(browser, browser->top);

    browser->find_bar = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    gtk_widget_set_margin_start(browser->find_bar, 10);
    gtk_widget_set_margin_end(browser->find_bar, 10);
    gtk_widget_set_margin_bottom(browser->find_bar, 6);
    browser->find_entry = gtk_search_entry_new();
    gtk_widget_set_hexpand(browser->find_entry, TRUE);
    gtk_search_entry_set_placeholder_text(GTK_SEARCH_ENTRY(browser->find_entry),
                                           "Find in page");
    GtkWidget *find_previous = gtk_button_new_with_label("Previous");
    GtkWidget *find_next = gtk_button_new_with_label("Next");
    GtkWidget *find_close = gtk_button_new_with_label("Close");
    gtk_box_append(GTK_BOX(browser->find_bar), browser->find_entry);
    gtk_box_append(GTK_BOX(browser->find_bar), find_previous);
    gtk_box_append(GTK_BOX(browser->find_bar), find_next);
    gtk_box_append(GTK_BOX(browser->find_bar), find_close);
    gtk_box_append(GTK_BOX(root), browser->find_bar);
    gtk_widget_set_visible(browser->find_bar, FALSE);
    g_signal_connect(browser->find_entry, "search-changed",
                     G_CALLBACK(find_update), browser);
    g_signal_connect(find_previous, "clicked",
                     G_CALLBACK(find_previous_clicked), browser);
    g_signal_connect(find_next, "clicked",
                     G_CALLBACK(find_next_clicked), browser);
    g_signal_connect(find_close, "clicked",
                     G_CALLBACK(find_close_clicked), browser);

    GtkWidget *pages = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_set_vexpand(pages, TRUE);
    gtk_box_append(GTK_BOX(root), pages);
    GtkWidget *stack = gtk_stack_new();
    gtk_widget_set_vexpand(stack, TRUE);
    gtk_widget_set_hexpand(stack, TRUE);
    GtkWidget *canvas = gtk_overlay_new();
    gtk_widget_set_vexpand(canvas, TRUE);
    gtk_box_append(GTK_BOX(pages), canvas);
    gtk_overlay_set_child(GTK_OVERLAY(canvas), stack);
    home_page_init(&browser->home, GTK_WINDOW(browser->window), browser->state,
                   browser->data_dir, home_navigate, save_home, browser);
    gtk_overlay_add_overlay(GTK_OVERLAY(canvas), browser->home.root);
    link_preview_init(&browser->preview, GTK_OVERLAY(canvas), preview_action, browser);
    split_view_init(&browser->split, GTK_STACK(stack));
    tab_actions_drop_zone(stack, &tab_actions);

    browser->status = gtk_label_new("");
    gtk_widget_set_visible(browser->status, FALSE);
    g_signal_connect(browser->status, "notify::label", G_CALLBACK(status_changed), browser);
    gtk_label_set_ellipsize(GTK_LABEL(browser->status), PANGO_ELLIPSIZE_END);
    gtk_label_set_xalign(GTK_LABEL(browser->status), 0);
    gtk_widget_set_margin_start(browser->status, 10);
    gtk_widget_set_margin_top(browser->status, 4);
    gtk_widget_set_margin_bottom(browser->status, 4);
    gtk_box_append(GTK_BOX(root), browser->status);

    g_signal_connect(browser->address, "clicked", G_CALLBACK(edit_address), browser);
    g_signal_connect_after(browser->tabs, "switch-page", G_CALLBACK(switch_tab), browser);
    g_signal_connect_after(browser->tabs, "page-reordered", G_CALLBACK(tabs_changed), browser);
    g_signal_connect_after(browser->tabs, "page-removed", G_CALLBACK(tabs_changed), browser);

    GtkEventController *keys = gtk_event_controller_key_new();
    g_signal_connect(keys, "key-pressed", G_CALLBACK(key_pressed), browser);
    g_signal_connect(keys, "key-released", G_CALLBACK(key_released), browser);
    gtk_event_controller_set_propagation_phase(keys, GTK_PHASE_CAPTURE);
    gtk_widget_add_controller(browser->window, keys);

    if (browser == browser->profile) {
        g_signal_connect(browser->network_session, "download-started",
                         G_CALLBACK(download_started), browser);
        initialize_filter_engine(browser);
    }
    if (slot >= 0) restore_session(browser, (guint)slot);
    else new_tab(NULL, browser);
    browser->sleep_timeout = g_timeout_add_seconds(30, sleep_idle_tab, browser);
    gtk_window_present(GTK_WINDOW(browser->window));
}

static Browser *another_window(Browser *source, int slot) {
    Browser *profile = source->profile;
    Browser *next = g_new0(Browser, 1);
    next->profile = profile;
    next->app = profile->app;
    next->state = profile->state;
    next->state_path = profile->state_path;
    next->data_dir = profile->data_dir;
    next->profile_name = profile->profile_name;
    next->network_session = profile->network_session;
    next->space_sessions = profile->space_sessions;
    next->filter_store = profile->filter_store;
    next->filter_entries = profile->filter_entries;
    next->filter_lists_path = profile->filter_lists_path;
    next->http_session = profile->http_session;
    next->userscripts_path = profile->userscripts_path;
    next->extensions_path = profile->extensions_path;
    next->extension_backgrounds = profile->extension_backgrounds;
    next->spaces = g_new0(Spaces, 1);
    next->spaces->items = g_ptr_array_ref(profile->spaces->items);
    next->spaces->active = source->spaces->active;
    read_preferences(next);
    show_browser_window(next, slot);
    return next;
}

static void new_window(GtkButton *button, Browser *browser) {
    (void)button;
    another_window(browser, -1);
}

static void activate(GtkApplication *app, gpointer user_data) {
    (void)app;
    Browser *profile = user_data;
    Browser *active = active_browser(profile);
    if (active) {
        gtk_window_present(GTK_WINDOW(active->window));
        return;
    }
    if (profile->quitting) return;
    if (profile->window) {
        another_window(profile, -1);
        return;
    }
    guint count = g_str_equal(profile->startup_mode, "restore") ?
        tab_session_window_count(profile->state) : 1;
    show_browser_window(profile, 0);
    for (guint i = 1; i < count; i++) another_window(profile, (int)i);
    if (count > 1) gtk_window_present(GTK_WINDOW(profile->window));
    queue_space_cleanup(profile);
}

static char *profile_slug_from_environment(void) {
    const char *requested = g_getenv("SEARCH_LINUX_PROFILE");
    if (!requested || !*requested) return g_strdup("default");
    if (strlen(requested) > 32 || !g_ascii_isalpha(requested[0])) {
        g_warning("Ignoring invalid SEARCH_LINUX_PROFILE; use 1-32 letters, digits or hyphens");
        return g_strdup("default");
    }
    char *slug = g_ascii_strdown(requested, -1);
    for (char *p = slug; *p; p++) {
        if (!g_ascii_isalnum(*p) && *p != '-') {
            g_warning("Ignoring invalid SEARCH_LINUX_PROFILE; use 1-32 letters, digits or hyphens");
            g_free(slug);
            return g_strdup("default");
        }
    }
    return slug;
}

static gboolean web_process_extension_message(WebKitWebContext *context,
                                                WebKitUserMessage *message,
                                                gpointer user_data) {
    (void)context;
    (void)user_data;
    const char *name = webkit_user_message_get_name(message);
    if (!name || !g_str_equal(name, "search-linux-native-extension-ready"))
        return FALSE;

    g_debug("Native WebKit extension loaded");
    return TRUE;
}

static void initialize_web_process_extensions(WebKitWebContext *context,
                                                gpointer user_data) {
    (void)user_data;
    const char *directory = g_getenv("SEARCH_LINUX_WEB_PROCESS_EXTENSION_DIR");
    if (!directory || !*directory)
        directory = SEARCH_LINUX_WEB_PROCESS_EXTENSION_DIR;

    if (!g_file_test(directory, G_FILE_TEST_IS_DIR)) {
        g_warning("Native WebKit extension directory is unavailable: %s", directory);
        return;
    }

    /*
     * WebKit loads native modules in its isolated web process. This is not
     * the Chrome/Firefox WebExtensions API or a sandbox for untrusted modules.
     */
    webkit_web_context_set_web_process_extensions_directory(context, directory);
    webkit_web_context_set_web_process_extensions_initialization_user_data(
        context, g_variant_new_string("com.mrrex.SearchLinux"));
}

/* Only the primary instance should initialise WebKit or read and write a
 * profile. GtkApplication has already opened the display at startup. */
static void startup(GtkApplication *app, Browser *browser) {
    (void)app;
    browser->profile = browser;
    browser->windows = g_ptr_array_new();
    browser->filter_entries = g_ptr_array_new_with_free_func(imported_filter_free);
    browser->extension_backgrounds = g_hash_table_new_full(
        g_str_hash, g_str_equal, g_free, g_object_unref);
    browser->http_session = soup_session_new();

    char *profiles_root = g_build_filename(g_get_user_data_dir(),
        "search-linux", "profiles", NULL);
    char *cache_root = g_build_filename(g_get_user_cache_dir(),
        "search-linux", "profiles", NULL);
    if (g_str_equal(browser->profile_name, "default")) {
        /* Keep the original data paths so existing default-profile data survives. */
        browser->data_dir = g_build_filename(g_get_user_data_dir(),
            "search-linux", NULL);
        browser->network_session = g_object_ref(webkit_network_session_get_default());
    } else {
        browser->data_dir = g_build_filename(profiles_root,
            browser->profile_name, NULL);
        char *profile_cache = g_build_filename(cache_root,
            browser->profile_name, NULL);
        char *webkit_data = g_build_filename(browser->data_dir, "webkit", NULL);
        char *webkit_cache = g_build_filename(profile_cache, "webkit", NULL);
        g_mkdir_with_parents(webkit_data, 0700);
        g_mkdir_with_parents(webkit_cache, 0700);
        browser->network_session = webkit_network_session_new(webkit_data, webkit_cache);
        g_free(profile_cache);
        g_free(webkit_data);
        g_free(webkit_cache);
    }
    g_mkdir_with_parents(browser->data_dir, 0700);
    g_free(profiles_root);
    g_free(cache_root);

    browser->filter_lists_path = g_build_filename(browser->data_dir,
        "filter-lists", NULL);
    g_mkdir_with_parents(browser->filter_lists_path, 0700);
    browser->userscripts_path = g_build_filename(browser->data_dir,
        "userscripts", NULL);
    g_mkdir_with_parents(browser->userscripts_path, 0700);
    browser->extensions_path = g_build_filename(browser->data_dir, "extensions", NULL);
    g_mkdir_with_parents(browser->extensions_path, 0700);
    browser->state = g_key_file_new();
    browser->state_path = g_build_filename(browser->data_dir, "state.ini", NULL);
    g_key_file_load_from_file(browser->state, browser->state_path, G_KEY_FILE_KEEP_COMMENTS, NULL);
    browser->spaces = spaces_read(browser->state);
    /* Complete the legacy bookmark migration before a tile creates Home. */
    g_strfreev(bookmark_folders_load(browser, NULL));
    browser->space_sessions = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_object_unref);
    browser->attempted_cleanup = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
    downloads_init(&browser->downloads, browser->state, downloads_changed, retry_download, browser);
    read_preferences(browser);

    webkit_website_data_manager_set_favicons_enabled(
        webkit_network_session_get_website_data_manager(browser->network_session), TRUE);
    /* Configure extensions before the first WebKit web process is created. */
    WebKitWebContext *web_context = webkit_web_context_get_default();
    g_signal_connect(web_context, "initialize-web-process-extensions",
                     G_CALLBACK(initialize_web_process_extensions), NULL);
    g_signal_connect(web_context, "user-message-received",
                     G_CALLBACK(web_process_extension_message), browser);
}

static void open_files(GtkApplication *app, GFile **files, gint count,
                       const char *hint, Browser *browser) {
    (void)hint;
    activate(app, browser);
    browser = active_browser(browser);
    if (!browser) return;
    if (omnibox_visible(&browser->omnibox)) omnibox_hide(&browser->omnibox);
    for (int i = 0; i < count; i++) {
        if (!g_file_is_native(files[i]) && !g_file_has_uri_scheme(files[i], "http") &&
            !g_file_has_uri_scheme(files[i], "https")) continue;
        g_autofree char *uri = g_file_get_uri(files[i]);
        if (route_link(browser, uri, TRUE)) continue;
        BrowserTab *tab = current_tab(browser);
        if (tab && !tab->state->private_tab && !tab->state->pinned &&
            !link_preview_view(&browser->preview) && g_str_equal(tab->state->uri, "about:blank"))
            navigate(browser, uri);
        else
            add_tab(browser, uri);
    }
    if (current_view(browser)) gtk_widget_grab_focus(GTK_WIDGET(current_view(browser)));
}

static void clear_window(Browser *browser) {
    g_clear_handle_id(&browser->sleep_timeout, g_source_remove);
    g_clear_handle_id(&browser->save_timeout, g_source_remove);
    g_clear_handle_id(&browser->status_timeout, g_source_remove);
    /* close-request saved the session while the notebook was still alive. */
    engine_suggest_clear(&browser->omnibox.provider);
    home_page_clear(&browser->home);
    g_queue_clear_full(&browser->closed_tabs, session_tab_free);
    g_clear_pointer(&browser->spaces, spaces_free);
    g_clear_pointer(&browser->search_engine, g_free);
    g_clear_pointer(&browser->homepage, g_free);
    g_clear_pointer(&browser->startup_mode, g_free);
}

static void clear_browser(Browser *browser) {
    if (browser->network_session)
        g_signal_handlers_disconnect_by_data(browser->network_session, browser);
    if (browser->windows) {
        for (guint i = 0; i < browser->windows->len; i++) {
            Browser *other = g_ptr_array_index(browser->windows, i);
            if (other == browser) continue;
            clear_window(other);
            g_free(other);
        }
        g_clear_pointer(&browser->windows, g_ptr_array_unref);
    }
    clear_window(browser);
    g_object_unref(browser->app);
    if (browser->content_filter) webkit_user_content_filter_unref(browser->content_filter);
    if (browser->network_session) g_object_unref(browser->network_session);
    g_clear_pointer(&browser->space_sessions, g_hash_table_unref);
    g_clear_pointer(&browser->attempted_cleanup, g_hash_table_unref);
    g_queue_clear_full(&browser->pending_cleanup, g_free);
    if (browser->http_session) g_object_unref(browser->http_session);
    if (browser->filter_store) g_object_unref(browser->filter_store);
    if (browser->filter_entries) g_ptr_array_unref(browser->filter_entries);
    downloads_free(&browser->downloads);
    if (browser->extension_backgrounds) g_hash_table_unref(browser->extension_backgrounds);
    g_free(browser->filter_lists_path);
    g_free(browser->data_dir);
    g_free(browser->profile_name);
    g_free(browser->userscripts_path);
    g_free(browser->extensions_path);
    g_clear_pointer(&browser->state, g_key_file_unref);
    g_free(browser->state_path);
}

int main(int argc, char **argv) {
    Browser browser = {0};
    browser.profile_name = profile_slug_from_environment();
    char *application_id = g_str_equal(browser.profile_name, "default")
        ? g_strdup(APP_ID)
        : g_strdup_printf(APP_ID ".Profile.%s", browser.profile_name);
    browser.app = gtk_application_new(application_id, G_APPLICATION_HANDLES_OPEN);
    g_free(application_id);

    g_signal_connect(browser.app, "startup", G_CALLBACK(startup), &browser);
    g_signal_connect(browser.app, "open", G_CALLBACK(open_files), &browser);
    g_signal_connect(browser.app, "activate", G_CALLBACK(activate), &browser);
    int status = g_application_run(G_APPLICATION(browser.app), argc, argv);
    clear_browser(&browser);
    return status;
}
