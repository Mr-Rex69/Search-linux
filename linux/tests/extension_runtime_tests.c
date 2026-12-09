#define _POSIX_C_SOURCE 200809L
#include "extensions_runtime.h"

#include <gio/gio.h>
#include <glib.h>
#include <unistd.h>
#include <glib/gstdio.h>

static void test_install_and_uninstall(void) {
    GError *error = NULL;
    char *tmp = g_dir_make_tmp("search-linux-extension-XXXXXX", &error);
    g_assert_no_error(error);
    char *source = g_build_filename(tmp, "source", NULL);
    char *installed = g_build_filename(tmp, "installed", NULL);
    g_assert_cmpint(g_mkdir(source, 0700), ==, 0);

    char *manifest = g_build_filename(source, "manifest.json", NULL);
    char *script = g_build_filename(source, "content.js", NULL);
    g_assert_true(g_file_set_contents(manifest,
        "{\"manifest_version\":3,\"name\":\"Test\",\"version\":\"1\"}", -1, &error));
    g_assert_no_error(error);
    g_assert_true(g_file_set_contents(script, "globalThis.testExtension = true;", -1, &error));
    g_assert_no_error(error);

    char *id = browser_extension_install_directory(source, installed, &error);
    g_assert_no_error(error);
    g_assert_nonnull(id);
    char *installed_script = g_build_filename(installed, id, "content.js", NULL);
    g_assert_true(g_file_test(installed_script, G_FILE_TEST_IS_REGULAR));
    g_assert_true(browser_extension_uninstall(installed, id, &error));
    g_assert_no_error(error);
    g_assert_false(g_file_test(g_build_filename(installed, id, NULL), G_FILE_TEST_EXISTS));

    g_remove(installed_script);
    g_remove(script);
    g_remove(manifest);
    g_rmdir(source);
    g_rmdir(installed);
    g_rmdir(tmp);
    g_free(installed_script);
    g_free(id);
    g_free(script);
    g_free(manifest);
    g_free(installed);
    g_free(source);
    g_free(tmp);
}

static void test_reject_symlink_payload(void) {
    GError *error = NULL;
    char *tmp = g_dir_make_tmp("search-linux-extension-link-XXXXXX", &error);
    g_assert_no_error(error);
    char *source = g_build_filename(tmp, "source", NULL);
    char *installed = g_build_filename(tmp, "installed", NULL);
    char *outside = g_build_filename(tmp, "outside.js", NULL);
    g_assert_cmpint(g_mkdir(source, 0700), ==, 0);
    char *manifest = g_build_filename(source, "manifest.json", NULL);
    g_assert_true(g_file_set_contents(manifest,
        "{\"manifest_version\":3,\"name\":\"Test\",\"version\":\"1\"}", -1, &error));
    g_assert_no_error(error);
    g_assert_true(g_file_set_contents(outside, "not copied", -1, &error));
    g_assert_no_error(error);
    char *link = g_build_filename(source, "payload.js", NULL);
    g_assert_cmpint(symlink(outside, link), ==, 0);

    char *id = browser_extension_install_directory(source, installed, &error);
    g_assert_null(id);
    g_assert_error(error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA);
    g_clear_error(&error);

    g_remove(link);
    g_remove(manifest);
    g_remove(outside);
    g_rmdir(source);
    g_rmdir(tmp);
    g_free(link);
    g_free(manifest);
    g_free(outside);
    g_free(installed);
    g_free(source);
    g_free(tmp);
}

int main(int argc, char **argv) {
    g_test_init(&argc, &argv, NULL);
    g_test_add_func("/extensions/install-uninstall", test_install_and_uninstall);
    g_test_add_func("/extensions/reject-symlink", test_reject_symlink_payload);
    return g_test_run();
}
