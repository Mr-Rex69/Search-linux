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
    new_private_tab(NULL, &browser);
    gtk_editable_set_text(GTK_EDITABLE(browser.omnibox.entry), "record");
    g_assert_cmpuint(browser.omnibox.matches->items->len, ==, 0);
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
