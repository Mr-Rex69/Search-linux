#include "extensions.h"
#include <glib.h>

static void test_manifest_v3(void) {
    const char *json =
        "{\"manifest_version\":3,\"name\":\"Example\",\"version\":\"1.0\","
        "\"description\":\"A test extension\",\"permissions\":[\"storage\",\"tabs\"],"
        "\"host_permissions\":[\"https://example.com/*\"],"
        "\"content_scripts\":[{\"matches\":[\"https://example.com/*\"],"
        "\"js\":[\"content.js\"],\"css\":[\"content.css\"]}]}";
    GError *error = NULL;
    BrowserExtensionManifest *manifest =
        browser_extension_manifest_parse(json, -1, &error);
    g_assert_no_error(error);
    g_assert_nonnull(manifest);
    g_assert_cmpuint(manifest->manifest_version, ==, 3);
    g_assert_cmpstr(manifest->name, ==, "Example");
    g_assert_cmpstr(manifest->version, ==, "1.0");
    g_assert_cmpstr(manifest->permissions[0], ==, "storage");
    g_assert_cmpstr(manifest->host_permissions[0], ==, "https://example.com/*");
    g_assert_cmpuint(manifest->content_script_count, ==, 1);
    browser_extension_manifest_free(manifest);
}

static void test_manifest_v2(void) {
    const char *json = "{\"manifest_version\":2,\"name\":\"Legacy\",\"version\":\"2\"}";
    GError *error = NULL;
    BrowserExtensionManifest *manifest =
        browser_extension_manifest_parse(json, -1, &error);
    g_assert_no_error(error);
    g_assert_nonnull(manifest);
    g_assert_cmpuint(manifest->manifest_version, ==, 2);
    browser_extension_manifest_free(manifest);
}

static void test_wildcard_host_scheme(void) {
    const char *json =
        "{\"manifest_version\":3,\"name\":\"Wildcard\",\"version\":\"1\","
        "\"host_permissions\":[\"*://*.example.com/*\"],"
        "\"content_scripts\":[{\"matches\":[\"*://*/*\"],\"js\":[\"x.js\"]}]}";
    GError *error = NULL;
    BrowserExtensionManifest *manifest =
        browser_extension_manifest_parse(json, -1, &error);
    g_assert_no_error(error);
    g_assert_nonnull(manifest);
    browser_extension_manifest_free(manifest);
}

static void test_reject_invalid_host_permission(void) {
    const char *json =
        "{\"manifest_version\":3,\"name\":\"Bad host\",\"version\":\"1\","
        "\"host_permissions\":[\"file:///private/*\"]}";
    GError *error = NULL;
    g_assert_null(browser_extension_manifest_parse(json, -1, &error));
    g_assert_error(error, BROWSER_EXTENSION_ERROR,
                   BROWSER_EXTENSION_ERROR_INVALID_PATTERN);
    g_clear_error(&error);
}

static void test_reject_unsupported_version(void) {
    const char *json = "{\"manifest_version\":4,\"name\":\"Future\",\"version\":\"1\"}";
    GError *error = NULL;
    g_assert_null(browser_extension_manifest_parse(json, -1, &error));
    g_assert_error(error, BROWSER_EXTENSION_ERROR,
                   BROWSER_EXTENSION_ERROR_UNSUPPORTED_VERSION);
    g_clear_error(&error);
}

static void test_reject_bad_content_script_pattern(void) {
    const char *json =
        "{\"manifest_version\":3,\"name\":\"Bad\",\"version\":\"1\","
        "\"content_scripts\":[{\"matches\":[\"file:///etc/*\"],\"js\":[\"x.js\"]}]}";
    GError *error = NULL;
    g_assert_null(browser_extension_manifest_parse(json, -1, &error));
    g_assert_error(error, BROWSER_EXTENSION_ERROR,
                   BROWSER_EXTENSION_ERROR_INVALID_PATTERN);
    g_clear_error(&error);
}

static void test_reject_malformed_manifest(void) {
    GError *error = NULL;
    g_assert_null(browser_extension_manifest_parse("{bad", -1, &error));
    g_assert_nonnull(error);
    g_clear_error(&error);
    g_assert_null(browser_extension_manifest_parse("[]", -1, &error));
    g_assert_error(error, BROWSER_EXTENSION_ERROR,
                   BROWSER_EXTENSION_ERROR_INVALID_MANIFEST);
    g_clear_error(&error);
}

static void test_reject_missing_required_fields(void) {
    GError *error = NULL;
    g_assert_null(browser_extension_manifest_parse(
        "{\"manifest_version\":3,\"name\":\"No version\"}", -1, &error));
    g_assert_error(error, BROWSER_EXTENSION_ERROR,
                   BROWSER_EXTENSION_ERROR_INVALID_MANIFEST);
    g_clear_error(&error);
}


static void test_reject_content_script_path_traversal(void) {
    const char *json =
        "{\"manifest_version\":3,\"name\":\"Bad path\",\"version\":\"1\","
        "\"content_scripts\":[{\"matches\":[\"https://example.com/*\"],"
        "\"js\":[\"../outside.js\"]}]}";
    GError *error = NULL;
    g_assert_null(browser_extension_manifest_parse(json, -1, &error));
    g_assert_error(error, BROWSER_EXTENSION_ERROR,
                   BROWSER_EXTENSION_ERROR_INVALID_MANIFEST);
    g_clear_error(&error);
}

static void test_reject_invalid_run_at(void) {
    const char *json =
        "{\"manifest_version\":3,\"name\":\"Bad timing\",\"version\":\"1\","
        "\"content_scripts\":[{\"matches\":[\"https://example.com/*\"],"
        "\"js\":[\"content.js\"],\"run_at\":\"before_everything\"}]}";
    GError *error = NULL;
    g_assert_null(browser_extension_manifest_parse(json, -1, &error));
    g_assert_error(error, BROWSER_EXTENSION_ERROR,
                   BROWSER_EXTENSION_ERROR_INVALID_MANIFEST);
    g_clear_error(&error);
}

int main(int argc, char **argv) {
    g_test_init(&argc, &argv, NULL);
    g_test_add_func("/extensions/manifest-v3", test_manifest_v3);
    g_test_add_func("/extensions/manifest-v2", test_manifest_v2);
    g_test_add_func("/extensions/wildcard-host-scheme", test_wildcard_host_scheme);
    g_test_add_func("/extensions/invalid-host-permission", test_reject_invalid_host_permission);
    g_test_add_func("/extensions/unsupported-version", test_reject_unsupported_version);
    g_test_add_func("/extensions/bad-match-pattern", test_reject_bad_content_script_pattern);
    g_test_add_func("/extensions/malformed-manifest", test_reject_malformed_manifest);
    g_test_add_func("/extensions/missing-required-fields", test_reject_missing_required_fields);
    g_test_add_func("/extensions/content-script-path-traversal", test_reject_content_script_path_traversal);
    g_test_add_func("/extensions/invalid-run-at", test_reject_invalid_run_at);
    return g_test_run();
}
