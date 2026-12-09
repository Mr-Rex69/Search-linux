#include "userscripts.h"
#include <glib.h>

static void assert_patterns(const char *source, const char * const *expected) {
    char **actual = userscript_allow_list(source);
    if (!expected) {
        g_assert_null(actual);
        return;
    }
    g_assert_nonnull(actual);
    for (gsize i = 0; expected[i]; i++)
        g_assert_cmpstr(actual[i], ==, expected[i]);
    g_assert_null(actual[g_strv_length((char **)expected)]);
    g_strfreev(actual);
}

static void test_http_https(void) {
    const char *expected[] = { "http://example.com/*", "https://example.com/*", NULL };
    assert_patterns("// @match *://example.com/*", expected);
}

static void test_exact_schemes(void) {
    const char *expected[] = { "https://example.org/article/*", "http://example.net/*", NULL };
    assert_patterns("// @match https://example.org/article/*\n// @match http://example.net/*", expected);
}

static void test_leading_wildcard(void) {
    const char *expected[] = { "https://*.example.com/*", NULL };
    assert_patterns("// @match https://*.example.com/*", expected);
}

static void test_reject_unsafe_or_malformed(void) {
    assert_patterns(
        "// @match file:///etc/*\n"
        "// @match javascript:alert(1)\n"
        "// @match https://user@example.com/*\n"
        "// @match https://example.com?x=1\n"
        "// @match https://example.com/#frag\n"
        "// @match https://bad host/*\n"
        "// @match https://*bad.example/*\n"
        "// @match https://example.com\\\\private/*",
        NULL);
}

static void test_ports_and_bad_host_labels(void) {
    const char *expected[] = { "https://example.com:8443/*", NULL };
    assert_patterns("// @match https://example.com:8443/*", expected);
    assert_patterns(
        "// @match https://example..com/*\n"
        "// @match https://-bad.example/*\n"
        "// @match https://bad-.example/*\n"
        "// @match https://example.com:70000/*\n"
        "// @match https://example.com:0/*\n"
        "// @match https://example.com:abc/*\n"
        "// @match https://example.com:65536/*",
        NULL);
}

static void test_mixed_valid_invalid(void) {
    const char *expected[] = { "https://valid.example/*", NULL };
    assert_patterns("// @match file:///tmp/*\n// @match https://valid.example/*", expected);
}


static void test_exclude_patterns(void) {
    const char *expected[] = { "https://ads.example/*", "http://tracker.example/*", NULL };
    char **actual = userscript_block_list(
        "// @match https://site.example/*\n"
        "// @exclude https://ads.example/*\n"
        "// @exclude http://tracker.example/*");
    g_assert_nonnull(actual);
    for (gsize i = 0; expected[i]; i++)
        g_assert_cmpstr(actual[i], ==, expected[i]);
    g_assert_null(actual[g_strv_length((char **)expected)]);
    g_strfreev(actual);
    g_assert_null(userscript_block_list("// @exclude file:///private/*"));
}

static void test_metadata_values(void) {
    char *name = userscript_metadata_value("// @name Example Helper\n// @version 1.2\n// @description  Adds useful helpers", "name");
    char *version = userscript_metadata_value("// @name Example Helper\n// @version 1.2", "version");
    char *description = userscript_metadata_value("// @description  Adds useful helpers", "description");
    g_assert_cmpstr(name, ==, "Example Helper");
    g_assert_cmpstr(version, ==, "1.2");
    g_assert_cmpstr(description, ==, "Adds useful helpers");
    g_assert_null(userscript_metadata_value("// @name   ", "name"));
    g_assert_null(userscript_metadata_value("// @name Example", "description"));
    g_free(name); g_free(version); g_free(description);
}

static void test_run_at_metadata(void) {
    g_assert_cmpint(userscript_run_at("// @run-at document-start\n// @match https://example.com/*"),
                    ==, USERSCRIPT_RUN_AT_DOCUMENT_START);
    g_assert_cmpint(userscript_run_at("// @run-at document-end"),
                    ==, USERSCRIPT_RUN_AT_DOCUMENT_END);
    g_assert_cmpint(userscript_run_at("// @run-at document-idle"),
                    ==, USERSCRIPT_RUN_AT_DOCUMENT_END);
    g_assert_cmpint(userscript_run_at("// @match https://example.com/*"),
                    ==, USERSCRIPT_RUN_AT_DOCUMENT_END);
}

static void test_repeated_metadata_values(void) {
    char **grants = userscript_metadata_values(
        "// @grant GM_getValue\\n// @grant GM_setValue\\n// @grant none\\n", "grant");
    g_assert_nonnull(grants);
    g_assert_cmpstr(grants[0], ==, "GM_getValue");
    g_assert_cmpstr(grants[1], ==, "GM_setValue");
    g_assert_cmpstr(grants[2], ==, "none");
    g_assert_null(grants[3]);
    g_strfreev(grants);
    g_assert_null(userscript_metadata_values("// @name Example\\n", "grant"));
    g_assert_null(userscript_metadata_values(NULL, "grant"));
}

static void test_source_validation(void) {
    const char valid[] = "// @name Example\\nconsole.log('ok');";
    const char invalid_utf8[] = { (char)0xff, 0 };
    const char embedded_nul[] = { 'a', 0, 'b' };
    g_assert_true(userscript_source_is_valid(valid, sizeof(valid) - 1));
    g_assert_false(userscript_source_is_valid(invalid_utf8, 1));
    g_assert_false(userscript_source_is_valid(embedded_nul, sizeof(embedded_nul)));
    g_assert_false(userscript_source_is_valid(valid, 0));
    g_assert_false(userscript_source_is_valid(valid, 2 * 1024 * 1024 + 1));
    g_assert_false(userscript_source_is_valid(NULL, 10));
}

int main(int argc, char **argv) {
    g_test_init(&argc, &argv, NULL);
    g_test_add_func("/userscripts/http-https-expansion", test_http_https);
    g_test_add_func("/userscripts/exact-schemes", test_exact_schemes);
    g_test_add_func("/userscripts/leading-wildcard", test_leading_wildcard);
    g_test_add_func("/userscripts/reject-invalid", test_reject_unsafe_or_malformed);
    g_test_add_func("/userscripts/ports-and-host-labels", test_ports_and_bad_host_labels);
    g_test_add_func("/userscripts/mixed-valid-invalid", test_mixed_valid_invalid);
    g_test_add_func("/userscripts/run-at-metadata", test_run_at_metadata);
    g_test_add_func("/userscripts/metadata-values", test_metadata_values);
    g_test_add_func("/userscripts/repeated-metadata-values", test_repeated_metadata_values);
    g_test_add_func("/userscripts/source-validation", test_source_validation);
    g_test_add_func("/userscripts/exclude-patterns", test_exclude_patterns);
    return g_test_run();
}
