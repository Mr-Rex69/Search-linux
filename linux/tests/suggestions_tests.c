#include "suggestions.h"

static void rank_and_deduplicate(void) {
    g_autoptr(GKeyFile) state = g_key_file_new();
    history_visit(state, "https://example.com");
    history_visit(state, "https://other.test/example");
    const char *urls[] = {"https://example.com", "https://example.org"};
    const char *titles[] = {"Website", "Site"};
    g_key_file_set_string_list(state, "bookmark-folder-test", "items", urls, 2);
    g_key_file_set_string_list(state, "bookmark-folder-test", "titles", titles, 2);
    g_autoptr(Suggestions) matches = suggestions_new("EXAMPLE", FALSE, FALSE);
    suggestions_add_tab(matches, 1, "Example", "https://example.com", NULL, FALSE, 1);
    suggestions_finish(matches, state);
    g_assert_cmpuint(matches->items->len, ==, 3);
    for (guint i = 0; i < 3; i++) {
        SearchPick *pick = g_ptr_array_index(matches->items, i);
        g_assert_cmpuint(pick->source, ==, i);
    }
}

static void privacy(void) {
    g_autoptr(GKeyFile) state = g_key_file_new();
    history_visit(state, "https://example.org/history");
    g_autoptr(Suggestions) matches = suggestions_new("example", TRUE, FALSE);
    suggestions_add_tab(matches, 1, "Normal", "https://example.org", NULL, FALSE, 2);
    suggestions_add_tab(matches, 2, "Private", "https://example.org/2", NULL, TRUE, 3);
    suggestions_finish(matches, state);
    g_assert_cmpuint(matches->items->len, ==, 1);
    g_assert_cmpint(((SearchPick *)g_ptr_array_index(matches->items, 0))->tab_id, ==, 2);
}

static void tab_order(void) {
    g_autoptr(Suggestions) matches = suggestions_new("", FALSE, TRUE);
    suggestions_add_tab(matches, 1, "A", "https://same.org/", NULL, FALSE, 3);
    suggestions_add_tab(matches, 2, "B", "https://same.org/", NULL, FALSE, 10);
    suggestions_add_tab(matches, 3, "X", "https://private.org/", NULL, TRUE, 5);
    suggestions_finish(matches, NULL);
    g_assert_cmpuint(matches->items->len, ==, 2);
    g_assert_cmpint(((SearchPick *)g_ptr_array_index(matches->items, 0))->tab_id, ==, 2);
    g_autoptr(Suggestions) query = suggestions_new(" café  Work ", FALSE, TRUE);
    suggestions_add_tab(query, 1, "CAFÉ", "https://same.org/", "work", FALSE, 1);
    suggestions_finish(query, NULL);
    g_assert_cmpuint(query->items->len, ==, 1);
}

static void history_titles(void) {
    g_autoptr(GKeyFile) state = g_key_file_new();
    history_visit(state, "https://one.test");
    history_set_title(state, "https://one.test", "First website");
    history_visit(state, "https://two.test");
    history_visit(state, "https://one.test");
    history_visit(state, "https://user:password@site.test");
    history_visit(state, "file:///tmp/document");
    g_autoptr(Suggestions) matches = suggestions_new("first", FALSE, FALSE);
    suggestions_finish(matches, state);
    g_assert_cmpuint(matches->items->len, ==, 1);
    g_assert_cmpstr(((SearchPick *)g_ptr_array_index(matches->items, 0))->uri, ==, "https://one.test");
    gsize count = 0;
    g_auto(GStrv) urls = g_key_file_get_string_list(state, "history", "items", &count, NULL);
    g_assert_cmpuint(count, ==, 2);
    g_assert_cmpstr(urls[0], ==, "https://one.test");
    g_key_file_remove_group(state, "history", NULL);
    history_set_title(state, "https://one.test", "Delayed");
    g_assert_false(g_key_file_has_group(state, "history"));
}

int main(int argc, char **argv) {
    g_test_init(&argc, &argv, NULL);
    g_test_add_func("/suggestions/rank", rank_and_deduplicate);
    g_test_add_func("/suggestions/privacy", privacy);
    g_test_add_func("/suggestions/tab-order", tab_order);
    g_test_add_func("/suggestions/history", history_titles);
    return g_test_run();
}
