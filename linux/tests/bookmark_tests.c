#include "bookmarks.h"
#include <glib.h>
#include <string.h>

static void test_export_import_folders(void) {
    GPtrArray *input = g_ptr_array_new_with_free_func(bookmark_folder_free);
    BookmarkFolder *work = bookmark_folder_new("Work & Research");
    g_ptr_array_add(work->urls, g_strdup("https://example.com/a?x=1&y=2"));
    g_ptr_array_add(work->titles, g_strdup("Research & Notes"));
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
    g_assert_cmpstr(g_ptr_array_index(first->titles, 0), ==, "Research & Notes");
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
    g_assert_cmpstr(g_ptr_array_index(folder->titles, 0), ==, "one");
    g_ptr_array_unref(folders);
}

static void test_invalid_input(void) {
    GError *error = NULL;
    GPtrArray *folders = bookmark_html_import("<html>no links</html>", &error);
    g_assert_null(folders);
    g_assert_error(error, G_MARKUP_ERROR, G_MARKUP_ERROR_INVALID_CONTENT);
    g_clear_error(&error);
}


static void test_folder_rename_and_guards(void) {
    GKeyFile *state = g_key_file_new();
    const char *names[] = {"Bookmarks", "Reading", NULL};
    g_key_file_set_string_list(state, "bookmark-folders", "names", names, 2);
    const char *urls[] = {"https://example.com", NULL};
    char *hash = g_compute_checksum_for_string(G_CHECKSUM_SHA256, "Reading", -1);
    char *group = g_strdup_printf("bookmark-folder-%s", hash);
    g_key_file_set_string_list(state, group, "items", urls, 1);
    GError *error = NULL;
    g_assert_true(bookmark_folder_rename(state, "Reading", "Research", &error));
    g_assert_no_error(error);
    g_assert_false(g_key_file_has_group(state, group));
    g_free(hash); g_free(group);
    hash = g_compute_checksum_for_string(G_CHECKSUM_SHA256, "Research", -1);
    group = g_strdup_printf("bookmark-folder-%s", hash);
    gsize count = 0;
    char **saved = g_key_file_get_string_list(state, group, "items", &count, NULL);
    g_assert_cmpuint(count, ==, 1);
    g_assert_cmpstr(saved[0], ==, "https://example.com");
    g_strfreev(saved);
    g_assert_false(bookmark_folder_rename(state, "Bookmarks", "Main", &error));
    g_assert_error(error, G_MARKUP_ERROR, G_MARKUP_ERROR_INVALID_CONTENT);
    g_clear_error(&error);
    g_free(hash); g_free(group); g_key_file_unref(state);
}

static void test_folder_delete_moves_bookmarks(void) {
    GKeyFile *state = g_key_file_new();
    const char *names[] = {"Bookmarks", "Later", NULL};
    g_key_file_set_string_list(state, "bookmark-folders", "names", names, 2);
    const char *base[] = {"https://same.example", NULL};
    const char *later[] = {"https://same.example", "https://new.example", NULL};
    char *base_hash = g_compute_checksum_for_string(G_CHECKSUM_SHA256, "Bookmarks", -1);
    char *later_hash = g_compute_checksum_for_string(G_CHECKSUM_SHA256, "Later", -1);
    char *base_group = g_strdup_printf("bookmark-folder-%s", base_hash);
    char *later_group = g_strdup_printf("bookmark-folder-%s", later_hash);
    g_key_file_set_string_list(state, base_group, "items", base, 1);
    g_key_file_set_string_list(state, later_group, "items", later, 2);
    GError *error = NULL;
    g_assert_true(bookmark_folder_delete(state, "Later", &error));
    g_assert_no_error(error);
    gsize count = 0;
    char **saved = g_key_file_get_string_list(state, base_group, "items", &count, NULL);
    g_assert_cmpuint(count, ==, 2);
    g_assert_false(g_key_file_has_group(state, later_group));
    g_strfreev(saved);
    g_assert_false(bookmark_folder_delete(state, "Bookmarks", &error));
    g_assert_error(error, G_MARKUP_ERROR, G_MARKUP_ERROR_INVALID_CONTENT);
    g_clear_error(&error);
    g_free(base_hash); g_free(later_hash); g_free(base_group); g_free(later_group);
    g_key_file_unref(state);
}


static void test_bookmark_entry_update(void) {
    GKeyFile *state = g_key_file_new();
    char *hash = g_compute_checksum_for_string(G_CHECKSUM_SHA256, "Reading", -1);
    char *group = g_strdup_printf("bookmark-folder-%s", hash);
    const char *urls[] = {"https://old.example", "https://other.example", NULL};
    g_key_file_set_string_list(state, group, "items", urls, 2);
    GError *error = NULL;
    g_assert_true(bookmark_entry_update(state, "Reading", urls[0],
                                        "https://new.example/path", &error));
    g_assert_no_error(error);
    gsize count = 0;
    char **saved = g_key_file_get_string_list(state, group, "items", &count, NULL);
    g_assert_cmpuint(count, ==, 2);
    g_assert_cmpstr(saved[0], ==, "https://new.example/path");
    g_strfreev(saved);
    g_assert_false(bookmark_entry_update(state, "Reading", urls[1],
                                         "javascript:alert(1)", &error));
    g_assert_error(error, G_MARKUP_ERROR, G_MARKUP_ERROR_INVALID_CONTENT);
    g_clear_error(&error);
    g_free(hash); g_free(group); g_key_file_unref(state);
}
static void test_bookmark_entry_move(void) {
    GKeyFile *state = g_key_file_new();
    char *source_hash = g_compute_checksum_for_string(G_CHECKSUM_SHA256, "Later", -1);
    char *dest_hash = g_compute_checksum_for_string(G_CHECKSUM_SHA256, "Work", -1);
    char *source = g_strdup_printf("bookmark-folder-%s", source_hash);
    char *dest = g_strdup_printf("bookmark-folder-%s", dest_hash);
    const char *from[] = {"https://one.example", "https://two.example", NULL};
    const char *to[] = {"https://one.example", NULL};
    g_key_file_set_string_list(state, source, "items", from, 2);
    g_key_file_set_string_list(state, dest, "items", to, 1);
    GError *error = NULL;
    g_assert_true(bookmark_entry_move(state, "Later", "Work", from[0], &error));
    g_assert_no_error(error);
    gsize count = 0;
    char **saved = g_key_file_get_string_list(state, source, "items", &count, NULL);
    g_assert_cmpuint(count, ==, 1);
    g_assert_cmpstr(saved[0], ==, "https://two.example");
    g_strfreev(saved);
    saved = g_key_file_get_string_list(state, dest, "items", &count, NULL);
    g_assert_cmpuint(count, ==, 1);
    g_strfreev(saved);
    g_assert_true(bookmark_entry_move(state, "Later", "Work",
                                      "https://two.example", &error));
    g_assert_no_error(error);
    saved = g_key_file_get_string_list(state, source, "items", &count, NULL);
    g_assert_cmpuint(count, ==, 0);
    g_strfreev(saved);
    g_free(source_hash); g_free(dest_hash); g_free(source); g_free(dest);
    g_key_file_unref(state);
}

static void test_bookmark_title_storage(void) {
    GKeyFile *state = g_key_file_new();
    char *hash = g_compute_checksum_for_string(G_CHECKSUM_SHA256, "Reading", -1);
    char *group = g_strdup_printf("bookmark-folder-%s", hash);
    const char *urls[] = {"https://example.com", NULL};
    g_key_file_set_string_list(state, group, "items", urls, 1);
    GError *error = NULL;
    g_assert_true(bookmark_entry_set_title(state, "Reading", urls[0],
                                           "Example — Research", &error));
    g_assert_no_error(error);
    gsize count = 0;
    char **titles = g_key_file_get_string_list(state, group, "titles", &count, NULL);
    g_assert_cmpuint(count, ==, 1);
    g_assert_cmpstr(titles[0], ==, "Example — Research");
    g_strfreev(titles);
    g_assert_false(bookmark_entry_set_title(state, "Reading", "https://missing.example",
                                            "Missing", &error));
    g_assert_error(error, G_MARKUP_ERROR, G_MARKUP_ERROR_INVALID_CONTENT);
    g_clear_error(&error);
    g_free(hash); g_free(group); g_key_file_unref(state);
}

static void test_bookmark_folder_sort_keeps_titles_paired(void) {
    GKeyFile *state = g_key_file_new();
    char *hash = g_compute_checksum_for_string(G_CHECKSUM_SHA256, "Reading", -1);
    char *group = g_strdup_printf("bookmark-folder-%s", hash);
    const char *urls[] = {"https://z.example", "https://a.example", "https://m.example", NULL};
    const char *titles[] = {"Beta", "Zulu", "Alpha", NULL};
    g_key_file_set_string_list(state, group, "items", urls, 3);
    g_key_file_set_string_list(state, group, "titles", titles, 3);
    GError *error = NULL;
    g_assert_true(bookmark_folder_sort(state, "Reading", 0, &error));
    g_assert_no_error(error);
    gsize count = 0;
    char **saved_urls = g_key_file_get_string_list(state, group, "items", &count, NULL);
    g_assert_cmpuint(count, ==, 3);
    g_assert_cmpstr(saved_urls[0], ==, "https://m.example");
    g_assert_cmpstr(saved_urls[1], ==, "https://z.example");
    g_assert_cmpstr(saved_urls[2], ==, "https://a.example");
    char **saved_titles = g_key_file_get_string_list(state, group, "titles", &count, NULL);
    g_assert_cmpstr(saved_titles[0], ==, "Alpha");
    g_assert_cmpstr(saved_titles[1], ==, "Beta");
    g_assert_cmpstr(saved_titles[2], ==, "Zulu");
    g_strfreev(saved_urls);
    g_strfreev(saved_titles);
    g_assert_true(bookmark_folder_sort(state, "Reading", 3, &error));
    g_assert_no_error(error);
    saved_urls = g_key_file_get_string_list(state, group, "items", &count, NULL);
    g_assert_cmpstr(saved_urls[0], ==, "https://z.example");
    g_assert_cmpstr(saved_urls[2], ==, "https://a.example");
    g_strfreev(saved_urls);
    g_assert_false(bookmark_folder_sort(state, "Reading", 9, &error));
    g_assert_error(error, G_MARKUP_ERROR, G_MARKUP_ERROR_INVALID_CONTENT);
    g_clear_error(&error);
    g_free(hash); g_free(group); g_key_file_unref(state);
}

int main(int argc, char **argv) {
    g_test_init(&argc, &argv, NULL);
    g_test_add_func("/bookmarks/export-import-folders", test_export_import_folders);
    g_test_add_func("/bookmarks/reject-unsafe-duplicates", test_reject_unsafe_and_duplicate_urls);
    g_test_add_func("/bookmarks/invalid-input", test_invalid_input);
    g_test_add_func("/bookmarks/folder-rename", test_folder_rename_and_guards);
    g_test_add_func("/bookmarks/folder-delete-moves", test_folder_delete_moves_bookmarks);
    g_test_add_func("/bookmarks/entry-update", test_bookmark_entry_update);
    g_test_add_func("/bookmarks/entry-move", test_bookmark_entry_move);
    g_test_add_func("/bookmarks/title-storage", test_bookmark_title_storage);
    g_test_add_func("/bookmarks/folder-sort-paired", test_bookmark_folder_sort_keeps_titles_paired);
    return g_test_run();
}
