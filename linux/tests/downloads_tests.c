#include "downloads.h"
#include <glib/gstdio.h>

static void changed(gpointer data, const char *message) {
    (void)message;
    (*(int *)data)++;
}

static void restored(void) {
    int writes = 0;
    Downloads downloads = {0};
    g_autoptr(GKeyFile) state = g_key_file_new();
    g_key_file_set_string(state, "download-old", "path", "/tmp/Résumé.pdf");
    g_key_file_set_string(state, "download-old", "url", "https://files.example.org/mine");
    g_key_file_set_string(state, "download-new", "path", "/tmp/image.png");
    g_key_file_set_int64(state, "download-new", "started", 100);
    g_key_file_set_boolean(state, "download-new", "finished", TRUE);
    g_key_file_set_uint64(state, "download-new", "bytes", 123);
    g_key_file_set_string(state, "download-invalid", "path", "../missing");
    downloads_init(&downloads, state, changed, NULL, &writes);
    g_assert_cmpuint(downloads.items->len, ==, 2);
    DownloadItem *image = g_ptr_array_index(downloads.items, 0);
    DownloadItem *pdf = g_ptr_array_index(downloads.items, 1);
    g_assert_true(image->finished);
    g_assert_cmpuint(image->bytes, ==, 123);
    g_assert_true(pdf->failed);
    g_assert_false(pdf->finished);
    g_assert_true(g_key_file_get_boolean(state, "download-old", "failed", NULL));
    g_assert_false(download_matches(pdf, "résumé files.org"));
    g_assert_true(download_matches(pdf, "résumé files.example failed"));
    g_assert_false(download_matches(image, "résumé"));
    downloads.query = g_strdup("résumé");
    downloads_clear_finished(&downloads);
    g_clear_pointer(&downloads.query, g_free);
    g_assert_cmpuint(downloads.items->len, ==, 1);
    g_assert_false(g_key_file_has_group(state, "download-old"));
    g_assert_true(g_key_file_has_group(state, "download-new"));
    downloads_free(&downloads);
}

static void scope(void) {
    int writes = 0;
    Downloads downloads = {0};
    g_autoptr(GKeyFile) state = g_key_file_new();
    downloads_init(&downloads, state, changed, NULL, &writes);
    for (int i = 0; i < 4; i++) {
        DownloadItem *item = g_new0(DownloadItem, 1);
        item->owner = &downloads;
        item->private_tab = i < 2 ? 0 : i;
        item->finished = i != 1;
        g_ptr_array_add(downloads.items, item);
    }
    downloads_scope(&downloads, 2, "work");
    g_assert_false(download_matches(g_ptr_array_index(downloads.items, 0), NULL));
    g_assert_true(download_matches(g_ptr_array_index(downloads.items, 2), NULL));
    g_assert_false(download_matches(g_ptr_array_index(downloads.items, 3), NULL));
    downloads_clear_finished(&downloads);
    g_assert_cmpuint(downloads.items->len, ==, 3);
    downloads_forget_private(&downloads, 3);
    g_assert_cmpuint(downloads.items->len, ==, 2);
    downloads_scope(&downloads, 0, "work");
    downloads_clear_finished(&downloads);
    g_assert_cmpuint(downloads.items->len, ==, 1);
    DownloadItem *remaining = g_ptr_array_index(downloads.items, 0);
    g_assert_false(remaining->finished);
    g_assert_false(remaining->failed);
    downloads_free(&downloads);
}

static void forget_space(void) {
    int writes = 0;
    Downloads downloads = {0};
    g_autoptr(GKeyFile) state = g_key_file_new();
    downloads_init(&downloads, state, changed, NULL, &writes);
    for (int i = 0; i < 3; i++) {
        DownloadItem *item = g_new0(DownloadItem, 1);
        item->owner = &downloads;
        item->space = g_strdup(i == 1 ? "keep" : "remove");
        item->group = g_strdup_printf("download-%d", i);
        g_key_file_set_string(state, item->group, "space", item->space);
        item->finished = i != 0;
        g_ptr_array_add(downloads.items, item);
    }
    g_assert_false(downloads_forget_space(&downloads, "remove"));
    g_assert_cmpuint(downloads.items->len, ==, 3);
    DownloadItem *first = g_ptr_array_index(downloads.items, 0);
    first->failed = TRUE;
    g_assert_true(downloads_forget_space(&downloads, "remove"));
    g_assert_cmpuint(downloads.items->len, ==, 1);
    g_assert_true(g_key_file_has_group(state, "download-1"));
    g_assert_false(g_key_file_has_group(state, "download-0"));
    g_assert_false(g_key_file_has_group(state, "download-2"));
    downloads_free(&downloads);
}

static void paths(void) {
    int writes = 0;
    Downloads downloads = {0};
    g_autoptr(GKeyFile) state = g_key_file_new();
    downloads_init(&downloads, state, changed, NULL, &writes);
    g_autofree char *dir = g_dir_make_tmp("search-download-test-XXXXXX", NULL);
    g_autofree char *first = g_build_filename(dir, "page.pdf", NULL);
    g_assert_true(g_file_set_contents(first, "keep", -1, NULL));
    DownloadItem *pending = g_new0(DownloadItem, 1);
    pending->owner = &downloads;
    pending->path = g_build_filename(dir, "page (1).pdf", NULL);
    g_ptr_array_add(downloads.items, pending);
    g_autofree char *dest = download_unique_path(&downloads, dir, "/outside/page.pdf");
    g_autofree char *expected = g_build_filename(dir, "page (2).pdf", NULL);
    g_assert_cmpstr(dest, ==, expected);
    g_autofree char *safe = download_unique_path(&downloads, dir, "../..");
    g_autofree char *fallback = g_build_filename(dir, "download", NULL);
    g_assert_cmpstr(safe, ==, fallback);
    downloads_free(&downloads);
    g_assert_cmpint(g_unlink(first), ==, 0);
    g_assert_cmpint(g_rmdir(dir), ==, 0);
}

int main(int argc, char **argv) {
    g_test_init(&argc, &argv, NULL);
    g_test_add_func("/downloads/history", restored);
    g_test_add_func("/downloads/scope", scope);
    g_test_add_func("/downloads/forget-space", forget_space);
    g_test_add_func("/downloads/paths", paths);
    return g_test_run();
}
