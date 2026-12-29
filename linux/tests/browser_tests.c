/* Exercise the real application callbacks with an isolated profile and local
 * pages. No test controls or alternate entry points ship in the browser. */
#define main search_linux_main
#include "../src/main.c"
#undef main

static void wait_for_title(Browser *browser, const char *title) {
    gint64 deadline = g_get_monotonic_time() + 10 * G_TIME_SPAN_SECOND;
    while (g_strcmp0(current_tab(browser)->state->title, title) != 0 &&
           g_get_monotonic_time() < deadline) {
        g_main_context_iteration(NULL, FALSE);
        g_usleep(1000);
    }
    g_assert_cmpstr(current_tab(browser)->state->title, ==, title);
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

    new_private_tab(NULL, &browser);
    WebKitNetworkSession *first = webkit_web_view_get_network_session(current_view(&browser));
    g_assert_true(webkit_network_session_is_ephemeral(first));
    new_private_tab(NULL, &browser);
    g_assert_true(first != webkit_web_view_get_network_session(current_view(&browser)));
    webkit_web_view_load_html(current_view(&browser), "<title>Private fixture</title>", NULL);
    wait_for_title(&browser, "Private fixture");
    close_tab(NULL, current_tab(&browser)->page);
    g_assert_true(g_queue_is_empty(&browser.closed_tabs));
    gtk_window_close(GTK_WINDOW(browser.window));
    g_autofree char *saved = NULL;
    g_assert_true(g_file_get_contents(browser.state_path, &saved, NULL, NULL));
    g_assert_null(strstr(saved, "Private fixture"));
    g_assert_nonnull(strstr(saved, "Local fixture"));
    clear_browser(&browser);
}

int main(int argc, char **argv) {
    g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);
    if (!gtk_init_check()) {
        if (g_getenv("SEARCH_REQUIRE_TEST_DISPLAY")) g_error("GTK display unavailable");
        return 77;
    }
    g_test_add_func("/browser/session", browser_session);
    return g_test_run();
}
