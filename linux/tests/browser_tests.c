/* Exercise the real application callbacks with an isolated profile and local
 * pages. No test controls or alternate entry points ship in the browser. */
#define main search_linux_main
#include "../src/main.c"
#undef main
#include "../src/home_tiles.h"
#include "x11_input.h"

static void wait_for_title(Browser *browser, const char *title) {
    gint64 deadline = g_get_monotonic_time() + 10 * G_TIME_SPAN_SECOND;
    while (g_strcmp0(current_tab(browser)->state->title, title) != 0 &&
           g_get_monotonic_time() < deadline) {
        g_main_context_iteration(NULL, FALSE);
        g_usleep(1000);
    }
    g_assert_cmpstr(current_tab(browser)->state->title, ==, title);
}

static void test_tab_switcher(Browser *browser) {
    Omnibox *box = &browser->omnibox;
    g_assert_true(key_pressed(NULL, GDK_KEY_k, 0, GDK_CONTROL_MASK, browser));
    g_assert_true(omnibox_visible(box));
    g_assert_cmpuint(box->matches->items->len, ==, 3);
    gtk_editable_set_text(GTK_EDITABLE(box->entry), "fixture");
    g_assert_cmpuint(box->matches->items->len, ==, 1);
    g_assert_true(key_pressed(NULL, GDK_KEY_Return, 0, 0, browser));
    g_assert_true(current_tab(browser) == tab_at(browser, 1));
    g_assert_false(omnibox_visible(box));
    g_assert_true(key_pressed(NULL, GDK_KEY_Tab, 0, GDK_CONTROL_MASK, browser));
    g_assert_true(current_tab(browser) == tab_at(browser, 1));
    key_released(NULL, GDK_KEY_Control_L, 0, 0, browser);
    g_assert_true(current_tab(browser) == tab_at(browser, 2));
    g_assert_null(tab_at(browser, 0)->view);

    history_visit(browser->state, "https://example.invalid/");
    history_set_title(browser->state, "https://example.invalid/", "A local history record");
    edit_address(NULL, browser);
    gtk_editable_set_text(GTK_EDITABLE(box->entry), "record");
    g_assert_cmpuint(box->matches->items->len, ==, 1);
    g_assert_true(omnibox_key(box, GDK_KEY_Down, 0));
    g_assert_nonnull(gtk_list_box_get_selected_row(GTK_LIST_BOX(box->list)));
    g_assert_true(omnibox_key(box, GDK_KEY_Escape, 0));
    g_assert_false(omnibox_visible(box));
    toggle_sidebar(NULL, browser);
    g_assert_false(gtk_widget_get_visible(browser->controls));
    toggle_layout(NULL, browser);
    g_assert_true(gtk_widget_get_visible(browser->controls));
    toggle_layout(NULL, browser);
}

static void test_split(Browser *browser) {
    BrowserTab *original = current_tab(browser);
    BrowserTab *second = tab_at(browser, 1);
    WebKitWebView *original_view = original->view;
    WebKitWebView *second_view = second->view;
    g_assert_true(join_split(original, second));
    g_assert_cmpuint(browser->split.count, ==, 2);
    g_assert_true(current_tab(browser) == second);
    g_assert_true(gtk_stack_get_visible_child(browser->split.stack) == browser->split.root);
    GdkModifierType mods = GDK_CONTROL_MASK | GDK_ALT_MASK;
    key_pressed(NULL, GDK_KEY_Left, 0, mods, browser);
    g_assert_true(current_view(browser) == original_view);
    key_pressed(NULL, GDK_KEY_Right, 0, mods, browser);
    g_assert_true(current_view(browser) == second_view);
    split_add(NULL, browser);
    g_assert_cmpuint(browser->split.count, ==, 3);
    BrowserTab *extra = current_tab(browser);
    g_assert_true(omnibox_visible(&browser->omnibox));
    omnibox_hide(&browser->omnibox);
    close_tab(NULL, extra->page);
    g_assert_cmpuint(browser->split.count, ==, 2);
    g_assert_true(current_view(browser) == second_view);
    split_toggle(NULL, browser);
    g_assert_cmpuint(browser->split.count, ==, 0);
    g_assert_true(original->view == original_view);
    g_assert_true(second->view == second_view);
    g_assert_true(gtk_stack_get_visible_child(browser->split.stack) == GTK_WIDGET(second_view));
    g_assert_cmpstr(webkit_web_view_get_title(second->view), ==, "Local fixture");
}

static void test_tab_actions(Browser *browser) {
    BrowserTab *tab = current_tab(browser);
    BrowserTab *first = tab_at(browser, 0);
    g_assert_true(tab->state->pinned);
    g_assert_true(drop_tab(tab->page, first->page));
    g_assert_true(tab_at(browser, 0) == tab);
    tab_command(tab->page, TAB_MUTE);
    g_assert_true(webkit_web_view_get_is_muted(tab->view));
    tab_command(tab->page, TAB_MUTE);
    g_assert_false(webkit_web_view_get_is_muted(tab->view));
    BrowserTab *other = tab_at(browser, 2);
    g_assert_true(drop_tab(other->page, NULL));
    g_assert_cmpuint(browser->split.count, ==, 2);
    split_toggle(NULL, browser);
    tab_command(other->page, TAB_DUPLICATE);
    g_assert_cmpint(gtk_notebook_get_n_pages(GTK_NOTEBOOK(browser->tabs)), ==, 4);
    add_tab_full(browser, "about:blank", TRUE);
    BrowserTab *private_tab = current_tab(browser);
    g_assert_false(drop_tab(other->page, NULL));
    tab_command(other->page, TAB_CLOSE_BELOW);
    g_assert_cmpint(gtk_notebook_get_n_pages(GTK_NOTEBOOK(browser->tabs)), ==, 4);
    g_assert_true(tab_at(browser, 3) == private_tab);
    tab_command(tab->page, TAB_CLOSE_OTHERS);
    g_assert_cmpint(gtk_notebook_get_n_pages(GTK_NOTEBOOK(browser->tabs)), ==, 3);
    g_assert_true(tab_at(browser, 1) == first);
    g_assert_true(tab_at(browser, 2) == private_tab);
    close_tab(NULL, private_tab->page);
    g_assert_true(current_tab(browser) == tab);
}

static DownloadItem *wait_for_download(Browser *browser, WebKitDownload *download) {
    gint64 end = g_get_monotonic_time() + 10 * G_TIME_SPAN_SECOND;
    while (g_get_monotonic_time() < end) {
        g_main_context_iteration(NULL, FALSE);
        DownloadItem *item = downloads_lookup(&browser->downloads, download);
        if (item && !item->download && (item->finished || item->failed)) return item;
        g_usleep(1000);
    }
    g_error("Download did not finish");
}

static void widget_picture(GtkWidget *window, const char *name);

static void test_space_download(Browser *browser, Space *work) {
    g_autofree char *dir = g_build_filename(browser->data_dir, "test downloads", NULL);
    g_assert_cmpint(g_mkdir_with_parents(dir, 0700), ==, 0);
    g_assert_true(spaces_edit(browser->spaces, work, work->name, dir, NULL));
    g_autofree char *file = g_build_filename(dir, "sample.txt", NULL);
    g_assert_true(g_file_set_contents(file, "local fixture", -1, NULL));
    g_autofree char *uri = g_filename_to_uri(file, NULL, NULL);
    g_autoptr(WebKitDownload) transfer = webkit_web_view_download_uri(current_view(browser), uri);
    DownloadItem *item = wait_for_download(browser, transfer);
    if (item->failed) g_error("Local download failed: %s", item->error);
    g_assert_true(item->finished);
    g_autofree char *expected = g_build_filename(dir, "sample (1).txt", NULL);
    g_assert_cmpstr(item->path, ==, expected);
    g_autofree char *copy = NULL;
    g_assert_true(g_file_get_contents(item->path, &copy, NULL, NULL));
    g_assert_cmpstr(copy, ==, "local fixture");
    g_autofree char *safe = download_unique_path(&browser->downloads, dir, "../..");
    g_autofree char *safe_expected = g_build_filename(dir, "download", NULL);
    g_assert_cmpstr(safe, ==, safe_expected);
    g_autoptr(WebKitDownload) cancelled = webkit_web_view_download_uri(current_view(browser), uri);
    webkit_download_cancel(cancelled);
    item = wait_for_download(browser, cancelled);
    g_assert_true(item->failed);
    g_assert_false(item->finished);
    Downloads *downloads = &browser->downloads;
    show_downloads(NULL, browser);
    g_assert_nonnull(downloads->window);
    g_assert_cmpuint(downloads->items->len, ==, 2);
    widget_picture(downloads->window, "downloads.png");
    gtk_editable_set_text(GTK_EDITABLE(downloads->search), "not present");
    g_assert_true(gtk_widget_get_visible(downloads->empty));
    gtk_editable_set_text(GTK_EDITABLE(downloads->search), "completed SAMPLE");
    g_assert_false(gtk_widget_get_visible(downloads->empty));
    g_signal_emit_by_name(downloads->clear, "clicked");
    g_assert_cmpuint(downloads->items->len, ==, 1);
    g_assert_true(g_file_test(expected, G_FILE_TEST_IS_REGULAR));
    g_assert_true(gtk_widget_get_visible(downloads->empty));
    gtk_window_close(GTK_WINDOW(downloads->window));
    g_assert_null(downloads->window);
    show_downloads(NULL, browser);
    g_assert_false(gtk_widget_get_visible(downloads->empty));
    g_signal_emit_by_name(downloads->clear, "clicked");
    g_assert_cmpuint(downloads->items->len, ==, 0);
    downloads_close(downloads);
}

static void received_script(GObject *object, GAsyncResult *result, gpointer data) {
    GError *error = NULL;
    JSCValue **out = data;
    *out = webkit_web_view_evaluate_javascript_finish(WEBKIT_WEB_VIEW(object), result, &error);
    g_assert_no_error(error);
    g_assert_nonnull(*out);
}

static JSCValue *run_script_in_world(WebKitWebView *view, const char *script, const char *world) {
    JSCValue *out = NULL;
    webkit_web_view_evaluate_javascript(view, script, -1, world, NULL, NULL, received_script, &out);
    while (!out) g_main_context_iteration(NULL, TRUE);
    return out;
}

static JSCValue *run_script(WebKitWebView *view, const char *script) {
    return run_script_in_world(view, script, NULL);
}

static void wait_for_load(WebKitWebView *view, const char *title) {
    gint64 end = g_get_monotonic_time() + 10 * G_TIME_SPAN_SECOND;
    while (g_get_monotonic_time() < end) {
        g_main_context_iteration(NULL, FALSE);
        if (!webkit_web_view_is_loading(view) && g_strcmp0(webkit_web_view_get_title(view), title) == 0) return;
        g_usleep(1000);
    }
    g_autoptr(JSCValue) rendered = run_script(view,
        "JSON.stringify([document.title, document.contentType, document.readyState, document.documentElement.outerHTML.slice(0,300)])");
    g_autofree char *summary = jsc_value_to_string(rendered);
    g_test_message("Rendered fixture: %s", summary);
    g_error("Waiting for %s, saw %s at %s (loading=%d)", title, webkit_web_view_get_title(view),
            webkit_web_view_get_uri(view), webkit_web_view_is_loading(view));
}

static void local_page(SoupServer *server, SoupServerMessage *message, const char *path,
                       GHashTable *query, gpointer data) {
    (void)server;
    (void)query;
    (void)data;
    const char *html;
    if (g_str_equal(path, "/first")) html = "<!DOCTYPE html><title>Sleep back</title><p>Back</p>"
        "<aside id='promo'>Announcement</aside><div class='adsbygoogle' id='ad'>Ad</div>";
    else if (g_str_equal(path, "/links"))
        html = "<!DOCTYPE html><title>Links</title><style>body{margin:0}"
            "a,button{display:block;width:100%;height:120px}</style>"
            "<a href='/first'>Open in the background</a>"
            "<a href='/second' target='_blank'>Open another page</a>"
            "<button onclick=\"window.open('/first')\">Open with JavaScript</button>"
            "<script>window.addEventListener('load',()=>{"
            "window.denied=window.open('/should-be-blocked')===null})</script>";
    else if (g_str_equal(path, "/second"))
        html = "<title>Sleep front</title><input><div style='height:4000px'>Page</div>";
    else {
        soup_server_message_set_status(message, SOUP_STATUS_NOT_FOUND, NULL);
        return;
    }
    soup_server_message_set_status(message, SOUP_STATUS_OK, NULL);
    soup_server_message_set_response(message, "text/html", SOUP_MEMORY_COPY, html, strlen(html));
}

static char *start_fixture_server(SoupServer *server) {
    soup_server_add_handler(server, NULL, local_page, NULL, NULL);
    g_assert_true(soup_server_listen_local(server, 0, SOUP_SERVER_LISTEN_IPV4_ONLY, NULL));
    GSList *uris = soup_server_get_uris(server);
    char *base = g_uri_to_string(uris->data);
    g_slist_free_full(uris, (GDestroyNotify)g_uri_unref);
    return base;
}

static gboolean report_test_load_failure(WebKitWebView *view, WebKitLoadEvent event,
                                         const char *uri, GError *error, gpointer data) {
    (void)view;
    (void)data;
    g_test_message("Fixture failed at stage %d for %s: %s", event, uri, error->message);
    return FALSE;
}

static gboolean element_hidden(WebKitWebView *view, const char *id) {
    g_autofree char *script = g_strdup_printf(
        "getComputedStyle(document.getElementById('%s')).display==='none'", id);
    g_autoptr(JSCValue) value = run_script(view, script);
    return jsc_value_to_boolean(value);
}

static void test_curtain(Browser *browser) {
    BrowserTab *tab = current_tab(browser);
    WebKitWebView *view = tab->view;
    g_assert_false(element_hidden(view, "promo"));
    show_element_hider(NULL, browser);
    g_autoptr(JSCValue) isolated = run_script(view, "typeof globalThis.searchPicker==='undefined'");
    g_assert_true(jsc_value_to_boolean(isolated));
    g_autoptr(JSCValue) picked = run_script_in_world(view,
        "searchPicker.paint(document.querySelector('#promo'));searchPicker.accept();true", CURTAIN_WORLD);
    g_assert_true(jsc_value_to_boolean(picked));
    while (g_object_get_data(G_OBJECT(view), "curtain-request")) g_main_context_iteration(NULL, TRUE);
    g_auto(GStrv) rules = element_rules_read(tab_settings(tab), tab->site_group);
    g_assert_cmpstr(rules[0], ==, "#promo");
    g_assert_true(element_hidden(view, "promo"));
    webkit_web_view_reload(view);
    wait_for_load(view, "Sleep back");
    g_assert_true(element_hidden(view, "promo"));
    show_element_hider(NULL, browser);
    g_assert_true(key_pressed(NULL, GDK_KEY_Escape, 0, 0, browser));
    g_assert_null(g_object_get_data(G_OBJECT(view), "curtain-request"));
    g_assert_true(element_hidden(view, "promo"));

    add_tab_full(browser, tab->state->uri, TRUE);
    BrowserTab *secret = current_tab(browser);
    wait_for_load(secret->view, "Sleep back");
    g_assert_false(element_hidden(secret->view, "promo"));
    curtain_result(secret->view, secret->site_group, CURTAIN_ADD, "p");
    g_auto(GStrv) private_rules = element_rules_read(tab_settings(secret), secret->site_group);
    g_assert_cmpstr(private_rules[0], ==, "p");
    g_assert_true(element_hidden(view, "promo"));
    g_assert_false(element_hidden(secret->view, "promo"));
    close_tab(NULL, secret->page);
    g_assert_true(current_tab(browser) == tab);
    curtain_result(view, tab->site_group, CURTAIN_RESTORE, "#promo");
    g_assert_false(element_hidden(view, "promo"));
    g_assert_null(element_rules_css(browser->state, tab->site_group));
}

static void test_site_card(Browser *browser) {
    BrowserTab *tab = current_tab(browser);
    SiteCard *card = &browser->card;
    g_test_message("Site card, native filter and autoplay");
    g_assert_true(browser->filters_prepared);
    g_assert_nonnull(browser->content_filter);
    g_assert_false(tab->filters_off);
    g_assert_true(element_hidden(tab->view, "ad"));
    g_assert_true(gtk_widget_get_visible(browser->search));
    g_assert_false(gtk_widget_get_visible(browser->address));
    g_signal_emit_by_name(g_object_get_data(G_OBJECT(tab->page), "sidebar-button"), "clicked");
    g_assert_true(gtk_widget_get_visible(card->popover));
    g_assert_cmpstr(gtk_editable_get_text(GTK_EDITABLE(card->entry)), ==, tab->state->uri);
    g_assert_true(gtk_check_button_get_active(GTK_CHECK_BUTTON(card->block)));
    g_assert_false(gtk_check_button_get_active(GTK_CHECK_BUTTON(card->awake)));
    gtk_check_button_set_active(GTK_CHECK_BUTTON(card->awake), TRUE);
    g_assert_true(site_option(tab, "keep-awake"));
    gtk_check_button_set_active(GTK_CHECK_BUTTON(card->awake), FALSE);
    gtk_check_button_set_active(GTK_CHECK_BUTTON(card->autoplay), TRUE);
    g_assert_false(webkit_settings_get_media_playback_requires_user_gesture(webkit_web_view_get_settings(tab->view)));
    gtk_check_button_set_active(GTK_CHECK_BUTTON(card->autoplay), FALSE);
    site_command(browser, SITE_ZOOM_IN);
    g_assert_cmpfloat_with_epsilon(webkit_web_view_get_zoom_level(tab->view), 1.1, 0.01);
    site_command(browser, SITE_ZOOM_RESET);
    gtk_check_button_set_active(GTK_CHECK_BUTTON(card->block), FALSE);
    g_assert_true(tab->filters_off);
    wait_for_load(tab->view, "Sleep back");
    g_assert_false(element_hidden(tab->view, "ad"));
    open_site_card(browser);
    gtk_check_button_set_active(GTK_CHECK_BUTTON(card->block), TRUE);
    g_assert_false(tab->filters_off);
    wait_for_load(tab->view, "Sleep back");
    g_assert_false(site_option(tab, "filters-off"));
    g_assert_true(element_hidden(tab->view, "ad"));
}

static void test_sleep(Browser *browser, const char *base) {
    BrowserTab *tab = current_tab(browser);
    g_signal_connect(tab->view, "load-failed", G_CALLBACK(report_test_load_failure), NULL);
    /* Loopback supplies ordinary HTTP history without depending on an
     * external service or granting access to a local directory on wake. */
    g_autofree char *first_uri = g_strconcat(base, "first", NULL);
    g_autofree char *second_uri = g_strconcat(base, "second", NULL);
    g_test_message("Loading two pages before sleep");
    webkit_web_view_load_uri(tab->view, first_uri);
    wait_for_load(tab->view, "Sleep back");
    test_site_card(browser);
    g_test_message("Picking, restoring and isolating hidden elements");
    test_curtain(browser);
    webkit_web_view_load_uri(tab->view, second_uri);
    wait_for_load(tab->view, "Sleep front");
    g_assert_true(webkit_web_view_can_go_back(tab->view));
    g_assert_false(tab_can_sleep(tab, FALSE));
    g_autoptr(JSCValue) before = run_script(tab->view, "window.scrollTo(0,425);window.scrollY");
    g_assert_cmpint(jsc_value_to_int32(before), ==, 425);

    add_tab(browser, "about:blank");
    tab_command(tab->page, TAB_KEEP_AWAKE);
    g_assert_false(tab_can_sleep(tab, FALSE));
    tab_command(tab->page, TAB_KEEP_AWAKE);
    g_assert_true(tab_can_sleep(tab, FALSE));
    tab->sleep.last_active = g_get_monotonic_time() - 31 * G_TIME_SPAN_MINUTE;
    g_key_file_set_integer(browser->state, "settings", "sleep-pace", 3);
    sleep_idle_tab(browser);
    g_assert_false(tab->sleep.checking);
    g_key_file_set_integer(browser->state, "settings", "sleep-pace", 0);
    sleep_idle_tab(browser);
    g_assert_true(tab->sleep.checking);
    while (tab->sleep.checking) g_main_context_iteration(NULL, TRUE);
    g_assert_null(tab->view);
    g_assert_null(g_object_get_data(G_OBJECT(tab->page), "content-manager"));
    g_assert_nonnull(tab->sleep.snapshot);
    g_test_message("Restoring HTTP history after sleep");
    select_tab(tab);
    g_signal_connect(tab->view, "load-failed", G_CALLBACK(report_test_load_failure), NULL);
    wait_for_load(tab->view, "Sleep front");
    g_assert_true(webkit_web_view_can_go_back(tab->view));
    g_autoptr(JSCValue) after = run_script(tab->view, "window.scrollY");
    g_assert_cmpint(jsc_value_to_int32(after), ==, 425);
    g_assert_null(tab->sleep.snapshot);

    refresh_user_scripts(browser);
    g_autoptr(JSCValue) changed = run_script(tab->view,
        "const i=document.querySelector('input');i.value='unsaved';i.dispatchEvent(new Event('input',{bubbles:true}));");
    tab_command(tab->page, TAB_SLEEP);
    while (tab->sleep.checking) g_main_context_iteration(NULL, TRUE);
    g_assert_nonnull(tab->view);
    g_assert_true(tab_sleep_busy(tab->view));
    g_test_message("Returning to the first HTTP page");
    webkit_web_view_go_back(tab->view);
    wait_for_load(tab->view, "Sleep back");
    g_assert_false(tab_sleep_busy(tab->view));
    tab_command(tab->page, TAB_SLEEP);
    while (tab->sleep.checking) g_main_context_iteration(NULL, TRUE);
    g_assert_null(tab->view);
    g_assert_true(current_tab(browser) != tab);
    g_assert_nonnull(current_view(browser));

    g_autofree char *file = g_build_filename(browser->data_dir, "test.html", NULL);
    g_assert_true(g_file_set_contents(file, "<!DOCTYPE html><title>Local file</title><p>Opened</p>", -1, NULL));
    g_autofree char *file_uri = g_filename_to_uri(file, NULL, NULL);
    g_test_message("Opening a local file");
    g_signal_connect(current_view(browser), "load-failed", G_CALLBACK(report_test_load_failure), NULL);
    webkit_web_view_load_uri(current_view(browser), file_uri);
    wait_for_load(current_view(browser), "Local file");
}

static GtkWidget *find_tooltip(GtkWidget *root, const char *tooltip) {
    if (g_strcmp0(gtk_widget_get_tooltip_text(root), tooltip) == 0) return root;
    for (GtkWidget *child = gtk_widget_get_first_child(root); child;
         child = gtk_widget_get_next_sibling(child)) {
        GtkWidget *found = find_tooltip(child, tooltip);
        if (found) return found;
    }
    return NULL;
}

static void test_download_context(Browser *browser, const char *base) {
    Downloads *downloads = &browser->downloads;
    g_autofree char *uri = g_strconcat(base, "first", NULL);
    g_autoptr(WebKitDownload) transfer = webkit_web_view_download_uri(current_view(browser), uri);
    webkit_download_cancel(transfer);
    DownloadItem *cancelled = wait_for_download(browser, transfer);
    g_assert_true(cancelled->failed);
    show_downloads(NULL, browser);
    GtkWidget *retry = find_tooltip(downloads->list, "Retry download");
    g_assert_nonnull(retry);
    g_assert_true(gtk_widget_get_visible(retry));
    g_signal_emit_by_name(retry, "clicked");
    gint64 end = g_get_monotonic_time() + 10 * G_TIME_SPAN_SECOND;
    while (g_get_monotonic_time() < end) {
        g_main_context_iteration(NULL, FALSE);
        DownloadItem *latest = g_ptr_array_index(downloads->items, 0);
        if (latest != cancelled && !latest->download) break;
        g_usleep(1000);
    }
    DownloadItem *latest = g_ptr_array_index(downloads->items, 0);
    g_assert_true(latest != cancelled);
    g_assert_true(latest->finished);
    g_assert_cmpuint(latest->bytes, >, 0);
    g_assert_nonnull(latest->group);
    g_assert_true(g_key_file_has_group(browser->state, latest->group));
    g_assert_cmpstr(latest->space, ==, browser->spaces->active->id);
    g_autofree char *kept = g_strdup(latest->path);

    new_private_tab(NULL, browser);
    g_assert_null(downloads->window);
    show_downloads(NULL, browser);
    g_assert_true(gtk_widget_get_visible(downloads->empty));
    g_autofree char *secret = g_strconcat(base, "second?private-download-marker", NULL);
    g_autoptr(WebKitDownload) private = webkit_web_view_download_uri(current_view(browser), secret);
    DownloadItem *private_item = wait_for_download(browser, private);
    g_assert_true(private_item->finished);
    g_assert_cmpint(private_item->private_tab, ==, current_tab(browser)->id);
    g_assert_null(private_item->group);
    g_assert_false(gtk_widget_get_visible(downloads->empty));
    g_assert_null(latest->row);
    g_autofree char *snapshot = g_key_file_to_data(browser->state, NULL, NULL);
    g_assert_null(strstr(snapshot, "private-download-marker"));
    close_tab(NULL, current_tab(browser)->page);
    g_assert_null(downloads->window);
    g_assert_cmpuint(downloads->items->len, ==, 2);
    show_downloads(NULL, browser);
    GtkWidget *remove = find_tooltip(downloads->list, "Remove from history");
    g_assert_nonnull(remove);
    g_signal_emit_by_name(remove, "clicked");
    g_assert_cmpuint(downloads->items->len, ==, 1);
    g_assert_true(g_file_test(kept, G_FILE_TEST_IS_REGULAR));
    downloads_clear_finished(downloads);
    downloads_close(downloads);
}

#ifdef SEARCH_X11_INPUT
static void settle(guint milliseconds) {
    gint64 end = g_get_monotonic_time() + milliseconds * G_TIME_SPAN_MILLISECOND;
    while (g_get_monotonic_time() < end) {
        g_main_context_iteration(NULL, FALSE);
        g_usleep(1000);
    }
}

static BrowserTab *click_link(Browser *browser, BrowserTab *from, int y, guint button,
                              GdkModifierType mods, const char *title, gboolean behind) {
    int count = gtk_notebook_get_n_pages(GTK_NOTEBOOK(browser->tabs));
    settle(200);
    fixture_click(GTK_WIDGET(from->view), 120, y, button, mods);
    gint64 end = g_get_monotonic_time() + 7 * G_TIME_SPAN_SECOND;
    while (g_get_monotonic_time() < end && gtk_notebook_get_n_pages(GTK_NOTEBOOK(browser->tabs)) == count)
        settle(10);
    g_assert_cmpint(gtk_notebook_get_n_pages(GTK_NOTEBOOK(browser->tabs)), ==, count + 1);
    BrowserTab *next = tab_at(browser, count);
    g_assert_nonnull(next->view);
    wait_for_load(next->view, title);
    g_assert_true(current_tab(browser) == (behind ? from : next));
    g_assert_cmpint(next->state->private_tab, ==, from->state->private_tab);
    g_assert_cmpstr(next->state->space_id, ==, from->state->space_id);
    g_assert_true(webkit_web_view_get_user_content_manager(next->view) !=
                  webkit_web_view_get_user_content_manager(from->view));
    return next;
}

static void test_link_input(Browser *browser, const char *base) {
    BrowserTab *tab = current_tab(browser);
    g_autofree char *uri = g_strconcat(base, "links", NULL);
    webkit_web_view_load_uri(tab->view, uri);
    wait_for_load(tab->view, "Links");
    g_autoptr(JSCValue) blocked = run_script(tab->view, "window.denied");
    g_assert_true(jsc_value_to_boolean(blocked));
    g_test_message("Shift-click a link to preview it");
    settle(200);
    fixture_click(GTK_WIDGET(tab->view), 120, 50, 1, GDK_SHIFT_MASK);
    gint64 until = g_get_monotonic_time() + 5 * G_TIME_SPAN_SECOND;
    while (!link_preview_view(&browser->preview) && g_get_monotonic_time() < until) settle(10);
    WebKitWebView *peek = link_preview_view(&browser->preview);
    g_assert_nonnull(peek);
    wait_for_load(peek, "Sleep back");
    g_signal_emit_by_name(browser->preview.close, "clicked");
    g_assert_true(current_tab(browser) == tab);
    g_assert_null(link_preview_view(&browser->preview));
    g_test_message("Ctrl-click a link");
    BrowserTab *child = click_link(browser, tab, 50, 1, GDK_CONTROL_MASK, "Sleep back", TRUE);
    g_assert_true(webkit_web_view_get_network_session(child->view) ==
                  webkit_web_view_get_network_session(tab->view));
    close_tab(NULL, child->page);
    g_test_message("Middle-click a link");
    child = click_link(browser, tab, 50, 2, 0, "Sleep back", TRUE);
    close_tab(NULL, child->page);
    g_test_message("Ctrl-Shift-click a link");
    child = click_link(browser, tab, 50, 1, GDK_CONTROL_MASK | GDK_SHIFT_MASK, "Sleep back", FALSE);
    close_tab(NULL, child->page);
    g_test_message("Open a target=_blank link");
    child = click_link(browser, tab, 165, 1, 0, "Sleep front", FALSE);
    close_tab(NULL, child->page);
    g_test_message("Open a script-created page and let it close itself");
    child = click_link(browser, tab, 285, 1, 0, "Sleep back", FALSE);
    int child_id = child->id;
    g_autoptr(JSCValue) has_opener = run_script(child->view,
        "setTimeout(()=>window.close(),50);window.opener!==null");
    g_assert_true(jsc_value_to_boolean(has_opener));
    gint64 end = g_get_monotonic_time() + 5 * G_TIME_SPAN_SECOND;
    while (tab_by_id(browser, child_id) && g_get_monotonic_time() < end) settle(10);
    g_assert_null(tab_by_id(browser, child_id));
    g_assert_true(current_tab(browser) == tab);
    g_test_message("Keep a private popup in the opener's ephemeral session");
    add_tab_full(browser, uri, TRUE);
    BrowserTab *secret = current_tab(browser);
    wait_for_load(secret->view, "Links");
    child = click_link(browser, secret, 285, 1, 0, "Sleep back", FALSE);
    WebKitNetworkSession *network = webkit_web_view_get_network_session(child->view);
    g_assert_true(webkit_network_session_is_ephemeral(network));
    g_assert_true(network == webkit_web_view_get_network_session(secret->view));
    close_tab(NULL, child->page);
    close_tab(NULL, secret->page);
    g_assert_true(current_tab(browser) == tab);
}
#endif

static void test_preview(Browser *browser, const char *base) {
    BrowserTab *parent = current_tab(browser);
    GtkNotebook *tabs = GTK_NOTEBOOK(browser->tabs);
    int initial_count = gtk_notebook_get_n_pages(tabs);
    guint initial_closed = g_queue_get_length(&browser->closed_tabs);
    g_autofree char *uri = g_strconcat(base, "second?preview-only", NULL);
    g_assert_true(open_link(parent->view, uri, LINK_PREVIEW));
    WebKitWebView *view = link_preview_view(&browser->preview);
    g_assert_nonnull(view);
    wait_for_load(view, "Sleep front");
    g_assert_true(front_view(browser) == view);
    g_assert_true(current_tab(browser) == parent);
    g_assert_false(gtk_widget_get_visible(front_tab(browser)->page));
    g_assert_null(tab_by_id(browser, front_tab(browser)->id));
    g_assert_false(tab_can_sleep(front_tab(browser), FALSE));
    g_autoptr(JSCValue) typed = run_script(view, "document.querySelector('input').value='Draft in preview'");
    g_clear_handle_id(&browser->save_timeout, g_source_remove);
    flush_session(browser);
    g_autofree char *saved = g_key_file_to_data(browser->state, NULL, NULL);
    g_assert_null(strstr(saved, "preview-only"));
    widget_picture(browser->window, "link-preview.png");

    g_autofree char *second = g_strconcat(base, "first", NULL);
    g_assert_true(open_link(view, second, LINK_PREVIEW));
    g_assert_true(view != front_view(browser));
    wait_for_load(front_view(browser), "Sleep back");
    g_assert_true(webkit_web_view_get_is_muted(view));
    g_assert_true(key_pressed(NULL, GDK_KEY_Escape, 0, 0, browser));
    g_assert_true(front_view(browser) == view);
    g_assert_false(webkit_web_view_get_is_muted(view));
    g_assert_cmpuint(g_queue_get_length(&browser->closed_tabs), ==, initial_closed);

    add_tab(browser, "about:blank");
    g_assert_null(link_preview_view(&browser->preview));
    g_assert_true(webkit_web_view_get_is_muted(view));
    close_tab(NULL, current_tab(browser)->page);
    g_assert_true(front_view(browser) == view);
    g_assert_true(key_pressed(NULL, GDK_KEY_Return, 0, GDK_CONTROL_MASK, browser));
    g_assert_null(link_preview_view(&browser->preview));
    g_assert_true(current_view(browser) == view);
    g_assert_cmpint(tab_position(current_tab(browser)), ==, tab_position(parent) + 1);
    g_autoptr(JSCValue) kept = run_script(view, "document.querySelector('input').value");
    g_autofree char *value = jsc_value_to_string(kept);
    g_assert_cmpstr(value, ==, "Draft in preview");
    close_tab(NULL, current_tab(browser)->page);
    g_assert_true(current_tab(browser) == parent);
    add_tab_full(browser, "about:blank", TRUE);
    BrowserTab *secret = current_tab(browser);
    g_assert_true(open_link(secret->view, second, LINK_PREVIEW));
    WebKitNetworkSession *session = webkit_web_view_get_network_session(front_view(browser));
    g_assert_true(webkit_network_session_is_ephemeral(session));
    g_assert_true(session != webkit_web_view_get_network_session(secret->view));
    wait_for_load(front_view(browser), "Sleep back");
    close_tab(NULL, secret->page);
    g_assert_null(link_preview_view(&browser->preview));
    g_assert_cmpint(gtk_notebook_get_n_pages(tabs), ==, initial_count);
    g_assert_true(current_tab(browser) == parent);
}

static void test_links(Browser *browser, const char *base) {
    BrowserTab *tab = current_tab(browser);
    g_autofree char *uri = g_strconcat(base, "first", NULL);
    g_assert_false(open_link(tab->view, "javascript:alert(1)", LINK_BACKGROUND));
    g_assert_true(open_link(tab->view, uri, LINK_SPLIT));
    BrowserTab *other = current_tab(browser);
    g_assert_true(other != tab);
    g_assert_true(split_view_contains(&browser->split, GTK_WIDGET(other->view)));
    wait_for_load(other->view, "Sleep back");
    close_tab(NULL, other->page);
    g_assert_true(current_tab(browser) == tab);
    if (g_strcmp0(g_getenv("SEARCH_TEST_X11_INPUT"), "1") != 0) return;
#ifdef SEARCH_X11_INPUT
    test_link_input(browser, base);
#else
    g_error("The Xvfb input tests require GTK X11, Xlib and Xtst development files");
#endif
}

static void test_spaces(Browser *browser) {
    g_assert_false(gtk_widget_get_visible(browser->space_panel.button));
    BrowserTab *home = current_tab(browser);
    WebKitWebView *home_view = home->view;
    Space *personal = browser->spaces->active;
    Space *work = spaces_add(browser->spaces, "Work", FALSE, NULL);
    Space *shared = spaces_add(browser->spaces, "Personal projects", TRUE, NULL);
    g_assert_cmpstr(home->state->space_id, ==, PERSONAL_SPACE_ID);
    switch_space(browser, work);
    g_assert_true(gtk_widget_get_visible(browser->space_panel.button));
    g_assert_false(gtk_widget_get_visible(home->page));
    g_assert_null(g_object_get_data(G_OBJECT(home->page), "sidebar-button"));
    BrowserTab *first = current_tab(browser);
    g_assert_true(visible_tab(browser, 0) == first);
    g_assert_false(join_split(home, first));
    g_assert_null(tab_by_id(browser, home->id));
    g_autoptr(Suggestions) results = lookup_suggestions(browser, "", TRUE);
    g_assert_cmpuint(results->items->len, ==, 1);
    WebKitNetworkSession *session = webkit_web_view_get_network_session(first->view);
    g_assert_true(session != browser->network_session);
    g_assert_false(webkit_network_session_is_ephemeral(session));
    test_space_download(browser, work);
    g_autoptr(SoupServer) server = soup_server_new(NULL, NULL);
    g_autofree char *base = start_fixture_server(server);
    test_download_context(browser, base);
    test_links(browser, base);
    test_preview(browser, base);
    test_sleep(browser, base);
    BrowserTab *second = current_tab(browser);
    g_assert_true(second != first);
    g_assert_true(webkit_web_view_get_network_session(second->view) == session);
    jump_relative(browser, 1);
    g_assert_true(current_tab(browser) == first);
    key_pressed(NULL, GDK_KEY_9, 0, GDK_CONTROL_MASK, browser);
    g_assert_true(current_tab(browser) == second);
    GdkModifierType mods = GDK_CONTROL_MASK | GDK_ALT_MASK;
    key_pressed(NULL, GDK_KEY_3, 0, mods, browser);
    g_assert_true(browser->spaces->active == shared);
    g_assert_true(webkit_web_view_get_network_session(current_view(browser)) == browser->network_session);
    close_tab(NULL, current_tab(browser)->page);
    g_assert_nonnull(current_view(browser));
    g_assert_true(tab_in_space(current_tab(browser)));
    tab_command(current_tab(browser)->page, TAB_CLOSE_OTHERS);
    key_pressed(NULL, GDK_KEY_2, 0, mods, browser);
    g_assert_true(current_tab(browser) == second);
    g_assert_true(visible_tab(browser, 0) == first);
    switch_space(browser, personal);
    g_assert_true(current_view(browser) == home_view);
    g_assert_true(gtk_widget_get_visible(home->page));
    g_assert_nonnull(g_object_get_data(G_OBJECT(home->page), "sidebar-button"));
    soup_server_disconnect(server);
}

/* Render just the isolated fixture window through GTK. No desktop capture
 * or user browsing data is involved. */
static void widget_picture(GtkWidget *window, const char *name) {
    const char *dir = g_getenv("SEARCH_TEST_SCREENSHOTS");
    if (!dir) return;
    gint64 settled = g_get_monotonic_time() + 350 * G_TIME_SPAN_MILLISECOND;
    while (g_get_monotonic_time() < settled) {
        g_main_context_iteration(NULL, FALSE);
        g_usleep(1000);
    }
    g_autoptr(GdkPaintable) paintable = gtk_widget_paintable_new(window);
    GtkSnapshot *snapshot = gtk_snapshot_new();
    gdk_paintable_snapshot(paintable, snapshot, gtk_widget_get_width(window), gtk_widget_get_height(window));
    g_autoptr(GskRenderNode) node = gtk_snapshot_free_to_node(snapshot);
    g_assert_nonnull(node);
    GskRenderer *renderer = gtk_native_get_renderer(GTK_NATIVE(window));
    g_autoptr(GdkTexture) texture = gsk_renderer_render_texture(renderer, node, NULL);
    g_assert_cmpint(g_mkdir_with_parents(dir, 0700), ==, 0);
    g_autofree char *path = g_build_filename(dir, name, NULL);
    g_assert_true(gdk_texture_save_to_png(texture, path));
}

static void fixture_picture(Browser *browser, const char *name) {
    widget_picture(browser->window, name);
}

static GtkWidget *find_named(GtkWidget *root, const char *name) {
    if (g_strcmp0(gtk_widget_get_name(root), name) == 0) return root;
    for (GtkWidget *child = gtk_widget_get_first_child(root); child;
         child = gtk_widget_get_next_sibling(child)) {
        GtkWidget *found = find_named(child, name);
        if (found) return found;
    }
    return NULL;
}

static void test_preferences(Browser *browser) {
    Omnibox *box = &browser->omnibox;
    edit_address(NULL, browser);
    gtk_editable_set_text(GTK_EDITABLE(box->entry), "quiet tea");
    g_assert_null(box->provider.pending);
    omnibox_hide(box);
    g_assert_true(key_pressed(NULL, GDK_KEY_comma, 0, GDK_CONTROL_MASK, browser));
    GtkWidget *window = GTK_WIDGET(browser->preferences);
    g_assert_nonnull(window);
    widget_picture(window, "settings.png");
    GtkWidget *search = find_named(window, "search-settings");
    GtkWidget *engine = find_named(window, "search-engine");
    GtkWidget *custom = find_named(window, "custom-search");
    GtkWidget *suggest = find_named(window, "custom-suggest");
    GtkWidget *save = find_named(window, "settings-save");
    GtkWidget *online = find_named(window, "suggest-online");
    GtkWidget *key = find_named(window, "new-tab");
    g_assert_nonnull(search);
    g_assert_nonnull(key);
    g_assert_false(gtk_widget_is_visible(key));
    gtk_editable_set_text(GTK_EDITABLE(search), "shortcut new tab");
    g_assert_true(gtk_widget_is_visible(key));
    g_assert_false(gtk_widget_is_visible(engine));
    gtk_editable_set_text(GTK_EDITABLE(search), "");
    g_assert_true(gtk_widget_is_visible(engine));
    g_assert_false(gtk_widget_is_visible(custom));
    gtk_drop_down_set_selected(GTK_DROP_DOWN(engine), 8);
    g_assert_true(gtk_widget_is_visible(custom));
    gtk_switch_set_active(GTK_SWITCH(online), TRUE);
    gtk_editable_set_text(GTK_EDITABLE(custom), "search.example.org/?q=%s");
    gtk_editable_set_text(GTK_EDITABLE(suggest), "http://example.org/suggest?q=%s");
    g_signal_emit_by_name(save, "clicked");
    g_assert_true(gtk_widget_is_visible(find_named(window, "settings-message")));
    g_assert_cmpstr(browser->search_engine, ==, "DuckDuckGo");
    g_assert_false(g_key_file_get_boolean(browser->state, "settings", "suggest-online", NULL));
    gtk_editable_set_text(GTK_EDITABLE(suggest), "https://example.org/suggest?q=%s");
    g_signal_emit_by_name(save, "clicked");
    g_assert_cmpstr(browser->search_engine, ==, "https://search.example.org/?q=%s");

    /* No iteration between entry and cancellation. No external request is sent. */
    edit_address(NULL, browser);
    g_assert_null(box->provider.pending);
    gtk_editable_set_text(GTK_EDITABLE(box->entry), "quiet tea");
    g_assert_nonnull(box->provider.pending);
    gtk_editable_set_text(GTK_EDITABLE(box->entry), "example.org");
    g_assert_null(box->provider.pending);
    gtk_editable_set_text(GTK_EDITABLE(box->entry), "quiet tea");
    search_tabs(NULL, browser);
    g_assert_null(box->provider.pending);
    gtk_editable_set_text(GTK_EDITABLE(box->entry), "quiet tea");
    g_assert_null(box->provider.pending);
    omnibox_hide(box);
    g_assert_null(box->provider.session);
    g_key_file_set_string(browser->state, "settings", "search-engine", "DuckDuckGo");
    g_key_file_set_boolean(browser->state, "settings", "suggest-online", FALSE);
    read_preferences(browser);
}

static void test_home(Browser *browser) {
    HomePage *home = &browser->home;
    g_assert_false(gtk_widget_get_visible(home->root));
    g_assert_true(home_tile_save(browser->state, NULL, "example.org", "Example", NULL));
    g_assert_true(home_tile_save(browser->state, NULL, "help.example.org", "Help", NULL));
    g_assert_true(home_tile_save(browser->state, NULL, "reading.example.org", "Reading", NULL));
    g_assert_true(home_tile_save(browser->state, NULL, "news.example.org", "News", NULL));
    g_key_file_set_boolean(browser->state, "home", "tiles", TRUE);
    g_key_file_set_integer(browser->state, "home", "mode", 2);
    home_page_apply(home);
    new_tab(NULL, browser);
    g_assert_false(omnibox_visible(&browser->omnibox));
    g_assert_true(gtk_widget_get_visible(home->root));
    g_assert_true(gtk_widget_get_visible(home->customize));
    g_assert_nonnull(gtk_flow_box_get_child_at_index(GTK_FLOW_BOX(home->tiles), 4));
    fixture_picture(browser, "new-tab.png");
    g_key_file_set_boolean(browser->state, "settings", "sidebar-right", TRUE);
    g_key_file_set_boolean(browser->state, "settings", "icons-only", TRUE);
    set_layout(browser, FALSE);
    g_assert_true(gtk_widget_get_first_child(browser->layout) == browser->root);
    g_assert_true(browser->sidebar.icons_only);
    fixture_picture(browser, "compact.png");
    set_layout(browser, TRUE);
    g_assert_true(gtk_widget_get_visible(browser->tabs));
    g_assert_false(gtk_widget_get_visible(browser->sidebar.scroll));
    fixture_picture(browser, "top.png");
    g_key_file_set_boolean(browser->state, "settings", "sidebar-right", FALSE);
    g_key_file_set_boolean(browser->state, "settings", "icons-only", FALSE);
    g_key_file_set_boolean(browser->state, "settings", "show-address", TRUE);
    set_layout(browser, FALSE);
    g_assert_true(gtk_widget_get_visible(browser->address));
    g_assert_true(gtk_widget_get_first_child(browser->layout) == browser->controls);
    g_key_file_set_boolean(browser->state, "settings", "show-address", FALSE);
    set_layout(browser, FALSE);
    home_settings_show(home);
    GListModel *windows = gtk_window_get_toplevels();
    gboolean found = FALSE;
    for (guint i = 0; i < g_list_model_get_n_items(windows); i++) {
        g_autoptr(GtkWindow) dialog = g_list_model_get_item(windows, i);
        if (g_object_get_data(G_OBJECT(dialog), "home-editor")) {
            found = TRUE;
            g_signal_emit_by_name(gtk_window_get_default_widget(dialog), "clicked");
            break;
        }
    }
    g_assert_true(found);
    new_private_tab(NULL, browser);
    g_assert_true(gtk_widget_get_visible(home->root));
    g_assert_false(gtk_widget_get_visible(home->customize));
    g_assert_null(gtk_flow_box_get_child_at_index(GTK_FLOW_BOX(home->tiles), 4));
    close_tab(NULL, current_tab(browser)->page);
    gtk_editable_set_text(GTK_EDITABLE(home->field), "about:blank");
    g_signal_emit_by_name(home->field, "activate");
    close_tab(NULL, current_tab(browser)->page);
    g_assert_false(gtk_widget_get_visible(home->root));
    g_key_file_set_boolean(browser->state, "home", "tiles", FALSE);
    g_key_file_set_integer(browser->state, "home", "mode", 0);
    home_page_apply(home);
    update_home(browser, TRUE);
}

static void save_now(Browser *browser) {
    g_clear_handle_id(&browser->profile->save_timeout, g_source_remove);
    flush_session(browser->profile);
}

static void test_windows(Browser *browser) {
    BrowserTab *before = current_tab(browser);
    Space *personal = browser->spaces->active;
    g_assert_true(key_pressed(NULL, GDK_KEY_n, 0, GDK_CONTROL_MASK, browser));
    Browser *other = g_ptr_array_index(browser->windows, browser->windows->len - 1);
    g_assert_true(other != browser);
    g_assert_true(other->window != browser->window);
    g_assert_true(other->state == browser->state);
    g_assert_true(other->spaces->items == browser->spaces->items);
    g_assert_cmpint(gtk_notebook_get_n_pages(GTK_NOTEBOOK(other->tabs)), ==, 1);
    g_assert_true(current_tab(browser) == before);
    g_assert_true(current_tab(other)->id != before->id);
    g_assert_true(webkit_web_view_get_network_session(current_view(other)) ==
                  webkit_web_view_get_network_session(before->view));
    g_assert_true(omnibox_visible(&other->omnibox));
    omnibox_hide(&other->omnibox);
    Space *work = g_ptr_array_index(other->spaces->items, 1);
    switch_space(other, work);
    g_assert_true(browser->spaces->active == personal);
    g_assert_true(other->spaces->active == work);
    g_assert_true(webkit_web_view_get_network_session(current_view(other)) == network_for_space(browser, work));
    g_key_file_set_string(other->state, "settings", "search-engine", "Qwant");
    preferences_applied(other);
    g_assert_cmpstr(browser->search_engine, ==, "Qwant");
    g_assert_cmpstr(other->search_engine, ==, "Qwant");
    webkit_web_view_load_html(current_view(other), "<title>Other window</title>", NULL);
    wait_for_title(other, "Other window");
    add_tab_full(other, "about:blank", TRUE);
    webkit_web_view_load_html(current_view(other), "<title>Secret window</title>", NULL);
    wait_for_title(other, "Secret window");
    save_now(other);
    g_assert_cmpuint(tab_session_window_count(browser->state), ==, 2);
    g_autofree char *snapshot = g_key_file_to_data(browser->state, NULL, NULL);
    g_assert_nonnull(strstr(snapshot, "Other window"));
    g_assert_null(strstr(snapshot, "Secret window"));
    g_autofree char *first_space = g_key_file_get_string(browser->state, "session", "active-space", NULL);
    int slot = g_strcmp0(first_space, work->id) == 0 ? 0 : 1;
    Browser *restored = another_window(other, slot);
    g_assert_true(restored->spaces->active == work);
    g_assert_cmpint(gtk_notebook_get_n_pages(GTK_NOTEBOOK(restored->tabs)), ==, 2);
    g_assert_true(restored->spaces->active != browser->spaces->active);
    g_assert_false(current_tab(restored)->state->private_tab);
    g_assert_cmpstr(current_tab(restored)->state->title, ==, "Other window");
    g_assert_null(tab_at(restored, 0)->view);
    gtk_window_close(GTK_WINDOW(restored->window));
    g_assert_true(restored->closing);
    gtk_window_close(GTK_WINDOW(other->window));
    g_assert_true(other->closing);
    g_assert_true(active_browser(browser) == browser);
    g_assert_true(current_tab(browser) == before);
    g_assert_cmpuint(tab_session_window_count(browser->state), ==, 1);
    g_autofree char *single = g_key_file_to_data(browser->state, NULL, NULL);
    g_assert_null(strstr(single, "Other window"));
    g_assert_null(strstr(single, "Secret window"));
}

static GtkWidget *child_dialog(GtkWidget *parent, const char *title) {
    GListModel *windows = gtk_window_get_toplevels();
    for (guint i = 0; i < g_list_model_get_n_items(windows); i++) {
        g_autoptr(GtkWindow) window = g_list_model_get_item(windows, i);
        if (gtk_window_get_transient_for(window) == GTK_WINDOW(parent) &&
            !g_strcmp0(gtk_window_get_title(window), title)) return GTK_WIDGET(window);
    }
    g_error("Missing dialog %s", title);
}

static GtkWidget *fixture_dialog(Browser *browser, const char *title) {
    return child_dialog(browser->window, title);
}

static void test_space_moves(Browser *profile) {
    g_test_message("Move tabs across shared and separate sign-ins");
    g_autoptr(SoupServer) server = soup_server_new(NULL, NULL);
    g_autofree char *base = start_fixture_server(server);
    g_autofree char *first = g_strconcat(base, "first", NULL);
    g_autofree char *links = g_strconcat(base, "links", NULL);
    Browser *browser = another_window(profile, -1);
    omnibox_hide(&browser->omnibox);
    Space *personal = browser->spaces->active;
    Space *work = g_ptr_array_index(browser->spaces->items, 1);
    Space *shared = g_ptr_array_index(browser->spaces->items, 2);
    BrowserTab *tab = current_tab(browser);
    WebKitWebView *view = tab->view;
    webkit_web_view_load_uri(view, first);
    wait_for_load(view, "Sleep back");
    g_autoptr(JSCValue) fixture = run_script(view,
        "localStorage.setItem('space-test','personal'); window.fixture=123");
    move_tab_to_space(tab->page, shared);
    g_assert_true(browser->spaces->active == shared);
    g_assert_true(current_view(browser) == view);
    g_autoptr(JSCValue) retained = run_script(view, "window.fixture");
    g_assert_cmpint(jsc_value_to_int32(retained), ==, 123);
    tab_command(tab->page, TAB_MOVE);
    GtkWidget *dialog = fixture_dialog(browser, "Move tab to space");
    gtk_drop_down_set_selected(GTK_DROP_DOWN(find_named(dialog, "space-destination")), 1);
    g_signal_emit_by_name(find_named(dialog, "move-tab"), "clicked");
    g_assert_true(browser->spaces->active == work);
    g_assert_true(current_tab(browser) == tab);
    wait_for_load(tab->view, "Sleep back");
    g_assert_true(webkit_web_view_get_network_session(tab->view) == network_for_space(profile, work));
    g_autoptr(JSCValue) fresh = run_script(tab->view,
        "localStorage.getItem('space-test')===null && typeof window.fixture==='undefined'");
    g_assert_true(jsc_value_to_boolean(fresh));
    g_assert_false(webkit_web_view_can_go_back(tab->view));
    add_tab(browser, links);
    BrowserTab *source = current_tab(browser);
    wait_for_load(source->view, "Links");
    move_tab_to_space(tab->page, personal);
    g_assert_true(current_tab(browser) == source);
    g_assert_false(gtk_widget_get_visible(tab->page));
    g_assert_null(tab->view);
    switch_space(browser, personal);
    g_assert_true(current_tab(browser) == tab);
    wait_for_load(tab->view, "Sleep back");
    g_autoptr(JSCValue) stored = run_script(tab->view, "localStorage.getItem('space-test')==='personal'");
    g_assert_true(jsc_value_to_boolean(stored));

    g_test_message("Enable routing from the space switcher");
    space_panel_routes(&browser->space_panel);
    dialog = fixture_dialog(browser, "Open links in spaces");
    gtk_check_button_set_active(GTK_CHECK_BUTTON(find_named(dialog, "route-links")), TRUE);
    gtk_editable_set_text(GTK_EDITABLE(find_named(dialog, "route-site")), first);
    gtk_drop_down_set_selected(GTK_DROP_DOWN(find_named(dialog, "space-destination")), 1);
    g_signal_emit_by_name(find_named(dialog, "set-rule"), "clicked");
    g_assert_true(space_route_target(profile->spaces, profile->state, first, FALSE) == work);
    widget_picture(dialog, "space-links.png");
    gtk_window_destroy(GTK_WINDOW(dialog));

    add_tab_full(browser, first, TRUE);
    BrowserTab *secret = current_tab(browser);
    wait_for_load(secret->view, "Sleep back");
    WebKitWebView *secret_view = secret->view;
    move_tab_to_space(secret->page, shared);
    g_assert_true(current_view(browser) == secret_view);
    g_assert_true(webkit_network_session_is_ephemeral(webkit_web_view_get_network_session(secret_view)));
    g_assert_true(open_link(secret_view, first, LINK_FOREGROUND));
    g_assert_true(current_tab(browser)->state->private_tab);
    g_assert_true(browser->spaces->active == shared);
    close_tab(NULL, current_tab(browser)->page);
    switch_space(browser, personal);
    g_assert_true(current_tab(browser) == tab);
    g_assert_true(open_link(tab->view, links, LINK_BACKGROUND));
    g_assert_true(browser->spaces->active == work);
    BrowserTab *routed = current_tab(browser);
    wait_for_load(routed->view, "Links");
    g_assert_true(webkit_web_view_get_network_session(routed->view) == network_for_space(profile, work));
    BrowserTab *before = current_tab(profile);
    g_assert_true(route_link(profile, first, TRUE));
    g_assert_true(profile->spaces->active == personal);
    g_assert_true(current_tab(profile) == before);
    g_assert_true(current_tab(browser) != routed);
    wait_for_load(current_view(browser), "Sleep back");
#ifdef SEARCH_X11_INPUT
    if (g_strcmp0(g_getenv("SEARCH_TEST_X11_INPUT"), "1") == 0) {
        g_test_message("Route a real target=_blank click and preserve a script-created opener");
        switch_space(browser, personal);
        webkit_web_view_load_uri(tab->view, links);
        wait_for_load(tab->view, "Links");
        BrowserTab *popup = click_link(browser, tab, 285, 1, 0, "Sleep back", FALSE);
        close_tab(NULL, popup->page);
        settle(200);
        fixture_click(GTK_WIDGET(tab->view), 120, 165, 1, 0);
        gint64 end = g_get_monotonic_time() + 5 * G_TIME_SPAN_SECOND;
        while (current_tab(browser) == tab && g_get_monotonic_time() < end) settle(10);
        g_assert_true(browser->spaces->active == work);
        wait_for_load(current_view(browser), "Sleep front");
    }
#endif
    space_routes_forget(browser->state, work->id);
    g_key_file_remove_key(browser->state, "settings", "route-links", NULL);
    gtk_window_close(GTK_WINDOW(browser->window));
    soup_server_disconnect(server);
}

static void checked_store(GObject *object, GAsyncResult *result, gpointer data) {
    g_autoptr(GError) error = NULL;
    GList *entries = webkit_website_data_manager_fetch_finish(
        WEBKIT_WEBSITE_DATA_MANAGER(object), result, &error);
    g_assert_no_error(error);
    *(int *)data = g_list_length(entries);
    g_list_free_full(entries, (GDestroyNotify)webkit_website_data_unref);
}

static int stored_sites(WebKitWebsiteDataManager *manager) {
    int count = -1;
    webkit_website_data_manager_fetch(manager, WEBKIT_WEBSITE_DATA_LOCAL_STORAGE,
                                      NULL, checked_store, &count);
    while (count == -1) g_main_context_iteration(NULL, TRUE);
    return count;
}

static void test_remove_space(Browser *browser) {
    g_test_message("Delete a space across windows without clearing shared sign-ins or saved files");
    BrowserTab *before = current_tab(browser);
    Space *home = spaces_home(browser->spaces);
    Space *temporary = spaces_add(browser->spaces, "Temporary", FALSE, NULL);
    g_autofree char *id = g_strdup(temporary->id);
    while (spaces_move(browser->spaces, temporary, -1)) {}
    switch_space(browser, temporary);
    Browser *other = another_window(browser, -1);
    omnibox_hide(&other->omnibox);
    g_assert_true(other->spaces->active == temporary);
    g_autoptr(SoupServer) server = soup_server_new(NULL, NULL);
    g_autofree char *base = start_fixture_server(server);
    g_autofree char *first = g_strconcat(base, "first", NULL);
    WebKitWebView *view = current_view(other);
    webkit_web_view_load_uri(view, first);
    wait_for_load(view, "Sleep back");
    g_autoptr(JSCValue) fixture = run_script(view, "localStorage.setItem('test','yes'); true");
    g_assert_true(jsc_value_to_boolean(fixture));
    g_autoptr(WebKitNetworkSession) session = g_object_ref(webkit_web_view_get_network_session(view));
    WebKitWebsiteDataManager *manager = webkit_network_session_get_website_data_manager(session);
    g_assert_cmpint(stored_sites(manager), >, 0);
    set_tab_pinned(current_tab(other), TRUE);
    add_tab(other, first);
    wait_for_load(current_view(other), "Sleep back");
    close_tab(NULL, current_tab(other)->page);
    g_assert_cmpint(g_queue_get_length(&other->closed_tabs), ==, 1);
    g_assert_true(open_link(view, first, LINK_PREVIEW));
    wait_for_load(front_view(other), "Sleep back");
    g_assert_true(space_route_set(browser->state, "sample.test", temporary));
    space_panel_manage(&browser->space_panel);
    GtkWidget *editor = fixture_dialog(browser, "Spaces");
    GtkWidget *edit = find_named(editor, "edit-space");
    g_assert_cmpstr(g_object_get_data(G_OBJECT(edit), "space-id"), ==, id);
    g_signal_emit_by_name(edit, "clicked");
    GtkWidget *remove = find_named(editor, "remove-space");
    g_assert_true(gtk_widget_get_visible(remove));
    g_signal_emit_by_name(remove, "clicked");
    GtkWidget *confirmation = child_dialog(editor, "Remove space");
    gtk_window_close(GTK_WINDOW(confirmation));
    g_assert_true(spaces_find(browser->spaces, id) == temporary);
    g_signal_emit_by_name(remove, "clicked");
    confirmation = child_dialog(editor, "Remove space");
    g_signal_emit_by_name(find_named(confirmation, "confirm-removal"), "clicked");
    g_assert_null(spaces_find(browser->spaces, id));
    g_assert_true(current_tab(browser) == before);
    g_assert_true(browser->spaces->active == home);
    g_assert_true(other->spaces->active == home);
    g_assert_null(link_preview_view(&other->preview));
    g_assert_true(g_queue_is_empty(&other->closed_tabs));
    g_assert_cmpint(gtk_notebook_get_n_pages(GTK_NOTEBOOK(other->tabs)), ==, 1);
    g_assert_false(g_key_file_has_key(browser->state, "space-routes", "sample.test", NULL));
    while (!g_queue_is_empty(&browser->pending_cleanup)) g_main_context_iteration(NULL, TRUE);
    g_assert_false(g_key_file_has_key(browser->state, "space-cleanup", id, NULL));
    g_assert_false(g_hash_table_contains(browser->space_sessions, id));
    g_assert_cmpint(stored_sites(manager), ==, 0);
    save_now(browser);
    g_autofree char *saved = g_key_file_to_data(browser->state, NULL, NULL);
    g_assert_null(strstr(saved, id));
    g_autofree char *file = g_build_filename(browser->data_dir, "test downloads", "sample (1).txt", NULL);
    g_assert_true(g_file_test(file, G_FILE_TEST_IS_REGULAR));
    gtk_window_close(GTK_WINDOW(other->window));
    soup_server_disconnect(server);
}

static void test_close_primary(Browser *browser) {
    Browser *other = another_window(browser, -1);
    gtk_window_close(GTK_WINDOW(browser->window));
    g_assert_true(browser->closing);
    g_assert_true(active_browser(browser) == other);
    g_assert_false(other->closing);
    omnibox_hide(&other->omnibox);
    webkit_web_view_load_html(current_view(other), "<title>Last open window</title>", NULL);
    wait_for_title(other, "Last open window");
    g_assert_cmpuint(browser->save_timeout, !=, 0);
    save_now(other);
    g_assert_cmpuint(tab_session_window_count(browser->state), ==, 1);
    Browser *last = another_window(other, -1);
    omnibox_hide(&last->omnibox);
    webkit_web_view_load_html(current_view(last), "<title>Quit together</title>", NULL);
    wait_for_title(last, "Quit together");
    g_assert_true(key_pressed(NULL, GDK_KEY_q, 0, GDK_CONTROL_MASK, last));
    g_assert_true(other->closing);
    g_assert_true(last->closing);
    g_assert_null(active_browser(browser));
    g_assert_cmpuint(tab_session_window_count(browser->state), ==, 2);
    g_autofree char *saved = NULL;
    g_assert_true(g_file_get_contents(browser->state_path, &saved, NULL, NULL));
    g_assert_nonnull(strstr(saved, "Last open window"));
    g_assert_nonnull(strstr(saved, "Quit together"));
    g_assert_null(strstr(saved, "Local fixture"));
    g_assert_null(strstr(saved, "Private fixture"));
}

static void browser_session(void) {
    Browser browser = {0};
    browser.profile_name = g_strdup("test");
    browser.app = gtk_application_new(NULL, G_APPLICATION_NON_UNIQUE);
    g_signal_connect(browser.app, "startup", G_CALLBACK(startup), &browser);
    g_assert_true(g_application_register(G_APPLICATION(browser.app), NULL, NULL));

    const char *uris[] = {"about:blank", "about:blank", "about:blank"};
    const char *titles[] = {"First", "Second", "Last"};
    const char *pins[] = {"true", "true", "false"};
    g_key_file_set_string_list(browser.state, "session", "tabs", uris, 3);
    g_key_file_set_string_list(browser.state, "session", "titles", titles, 3);
    g_key_file_set_string_list(browser.state, "session", "pinned", pins, 3);
    g_key_file_set_integer(browser.state, "session", "active", 1);
    activate(browser.app, &browser);
    g_assert_cmpint(gtk_notebook_get_n_pages(GTK_NOTEBOOK(browser.tabs)), ==, 3);
    g_assert_true(current_tab(&browser) == tab_at(&browser, 1));
    g_assert_null(tab_at(&browser, 0)->view);
    g_assert_nonnull(tab_at(&browser, 1)->view);
    g_assert_null(tab_at(&browser, 2)->view);
    g_assert_cmpstr(tab_at(&browser, 0)->state->title, ==, "First");
    g_assert_true(tab_at(&browser, 1)->state->pinned);
    g_assert_false(tab_at(&browser, 2)->state->pinned);
    webkit_web_view_load_html(current_view(&browser), "<title>Local fixture</title><p>OK</p>", NULL);
    wait_for_title(&browser, "Local fixture");
    select_tab(tab_at(&browser, 2));
    g_assert_nonnull(current_view(&browser));
    g_assert_null(tab_at(&browser, 0)->view);
    g_assert_true(gtk_widget_get_visible(browser.sidebar.scroll));
    set_layout(&browser, TRUE);
    g_assert_true(gtk_notebook_get_show_tabs(GTK_NOTEBOOK(browser.tabs)));
    set_layout(&browser, FALSE);
    g_assert_true(browser.sidebar.selected ==
        g_object_get_data(G_OBJECT(current_tab(&browser)->page), "sidebar-button"));

    test_tab_switcher(&browser);
    test_split(&browser);
    test_tab_actions(&browser);
    test_spaces(&browser);
    test_home(&browser);
    test_preferences(&browser);
    test_windows(&browser);
    test_space_moves(&browser);
    test_remove_space(&browser);
    guint closed_before_private = g_queue_get_length(&browser.closed_tabs);
    g_key_file_set_boolean(browser.state, "settings", "suggest-online", TRUE);
    new_private_tab(NULL, &browser);
    gtk_editable_set_text(GTK_EDITABLE(browser.omnibox.entry), "record");
    g_assert_cmpuint(browser.omnibox.matches->items->len, ==, 0);
    g_assert_null(browser.omnibox.provider.pending);
    g_key_file_set_boolean(browser.state, "settings", "suggest-online", FALSE);
    WebKitNetworkSession *first = webkit_web_view_get_network_session(current_view(&browser));
    g_assert_true(webkit_network_session_is_ephemeral(first));
    new_private_tab(NULL, &browser);
    g_assert_true(first != webkit_web_view_get_network_session(current_view(&browser)));
    webkit_web_view_load_html(current_view(&browser), "<title>Private fixture</title>", NULL);
    wait_for_title(&browser, "Private fixture");
    close_tab(NULL, current_tab(&browser)->page);
    g_assert_cmpuint(g_queue_get_length(&browser.closed_tabs), ==, closed_before_private);
    save_now(&browser);
    g_autofree char *saved = NULL;
    g_assert_true(g_file_get_contents(browser.state_path, &saved, NULL, NULL));
    g_assert_null(strstr(saved, "Private fixture"));
    g_assert_nonnull(strstr(saved, "Local fixture"));
    test_close_primary(&browser);
    clear_browser(&browser);
}

/* Isolate every writable profile location before GTK starts. WebKit also
 * needs the system's read-only MIME database and proxy schemas, which
 * G_TEST_OPTION_ISOLATE_DIRS hides along with the per-user directories. */
static void remove_test_dir(GFile *file) {
    if (g_file_query_file_type(file, G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS, NULL) == G_FILE_TYPE_DIRECTORY) {
        g_autoptr(GFileEnumerator) children = g_file_enumerate_children(file, G_FILE_ATTRIBUTE_STANDARD_NAME,
            G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS, NULL, NULL);
        GFile *child = NULL;
        while (children && g_file_enumerator_iterate(children, NULL, &child, NULL, NULL) && child)
            remove_test_dir(child);
    }
    g_file_delete(file, NULL, NULL);
}

int main(int argc, char **argv) {
    g_autofree char *dir = g_dir_make_tmp("search-webkit-XXXXXX", NULL);
    g_assert_nonnull(dir);
    g_autoptr(GFile) root = g_file_new_for_path(dir);
    g_assert_true(g_setenv("HOME", dir, TRUE));
    g_assert_true(g_setenv("GSETTINGS_BACKEND", "memory", TRUE));
    const char *keys[] = {"XDG_DATA_HOME", "XDG_CACHE_HOME", "XDG_CONFIG_HOME", "XDG_STATE_HOME"};
    for (guint i = 0; i < G_N_ELEMENTS(keys); i++) {
        g_autofree char *path = g_build_filename(dir, keys[i], NULL);
        g_assert_true(g_setenv(keys[i], path, TRUE));
    }
    g_test_init(&argc, &argv, NULL);
    if (!gtk_init_check()) {
        remove_test_dir(root);
        if (g_getenv("SEARCH_REQUIRE_TEST_DISPLAY")) g_error("GTK display unavailable");
        return 77;
    }
    g_test_add_func("/browser/session", browser_session);
    int status = g_test_run();
    remove_test_dir(root);
    return status;
}
