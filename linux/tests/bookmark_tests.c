#include "bookmarks.h"
#include <glib.h>
#include <string.h>

static void test_export_import_folders(void) {
    GPtrArray *input = g_ptr_array_new_with_free_func(bookmark_folder_free);
    BookmarkFolder *work = bookmark_folder_new("Work & Research");
    g_ptr_array_add(work->urls, g_strdup("https://example.com/a?x=1&y=2"));
    g_ptr_array_add(input, work);
    BookmarkFolder *personal = bookmark_folder_new("Personal");
    g_ptr_array_add(personal->urls, g_strdup("https://example.org/"));
    g_ptr_array_add(input, personal);

    char *html = bookmark_html_export(input);
    g_assert_nonnull(strstr(html, "<H3>Work &amp; Research</H3>"));
    GError *error = NULL;
    GPtrArray *output = bookmark_html_import(html, &error);
    g_assert_no_error(error);
    g_assert_nonnull(output);
    g_assert_cmpuint(output->len, ==, 2);
    BookmarkFolder *first = g_ptr_array_index(output, 0);
    g_assert_cmpstr(first->name, ==, "Work & Research");
    g_assert_cmpuint(first->urls->len, ==, 1);
    g_assert_cmpstr(g_ptr_array_index(first->urls, 0), ==,
                    "https://example.com/a?x=1&y=2");
    g_ptr_array_unref(output);
    g_free(html);
    g_ptr_array_unref(input);
}

static void test_reject_unsafe_and_duplicate_urls(void) {
    const char *html =
        "<H3>Links</H3><DL><p>"
        "<A HREF=\"javascript:alert(1)\">bad</A>"
        "<A HREF=\"https://example.com\">one</A>"
        "<A HREF=\"https://example.com\">duplicate</A>"
        "</DL>";
    GError *error = NULL;
    GPtrArray *folders = bookmark_html_import(html, &error);
    g_assert_no_error(error);
    g_assert_nonnull(folders);
    BookmarkFolder *folder = g_ptr_array_index(folders, 0);
    g_assert_cmpuint(folder->urls->len, ==, 1);
    g_assert_cmpstr(g_ptr_array_index(folder->urls, 0), ==,
                    "https://example.com");
    g_ptr_array_unref(folders);
}

static void test_invalid_input(void) {
    GError *error = NULL;
    GPtrArray *folders = bookmark_html_import("<html>no links</html>", &error);
    g_assert_null(folders);
    g_assert_error(error, G_MARKUP_ERROR, G_MARKUP_ERROR_INVALID_CONTENT);
    g_clear_error(&error);
}

int main(int argc, char **argv) {
    g_test_init(&argc, &argv, NULL);
    g_test_add_func("/bookmarks/export-import-folders", test_export_import_folders);
    g_test_add_func("/bookmarks/reject-unsafe-duplicates", test_reject_unsafe_and_duplicate_urls);
    g_test_add_func("/bookmarks/invalid-input", test_invalid_input);
    return g_test_run();
}
