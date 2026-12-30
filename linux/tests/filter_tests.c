#include "filters.h"

#include <glib.h>
#include <string.h>

static void test_supported_rules(void) {
    FilterParseStats stats;
    char *json = filters_convert_abp(
        "! title: sample\n||ads.example.com^\n||tracker.example.net^$third-party\n",
        &stats);
    g_assert_cmpuint(stats.accepted, ==, 2);
    g_assert_cmpuint(stats.skipped, ==, 0);
    g_assert_nonnull(strstr(json, "url-filter"));
    g_assert_nonnull(strstr(json, "ads"));
    g_assert_nonnull(strstr(json, "ads\\\\.example"));
    g_assert_nonnull(strstr(json, "third-party"));
    g_assert_nonnull(strstr(json, "\"type\":\"block\""));
    g_free(json);
}

static void test_unsupported_rules_are_skipped(void) {
    FilterParseStats stats;
    char *json = filters_convert_abp(
        "@@||allowed.example^\n||example.com^$script\n||bad_domain^\n",
        &stats);
    g_assert_cmpuint(stats.accepted, ==, 0);
    g_assert_cmpuint(stats.skipped, ==, 3);
    g_assert_cmpstr(json, ==, "[]");
    g_free(json);
}

static void test_comments_and_empty_list(void) {
    FilterParseStats stats;
    char *json = filters_convert_abp(
        "[Adblock Plus 2.0]\n! comment\n# cosmetic\n\n", &stats);
    g_assert_cmpuint(stats.accepted, ==, 0);
    g_assert_cmpuint(stats.skipped, ==, 0);
    g_assert_cmpstr(json, ==, "[]");
    g_free(json);
}

int main(int argc, char **argv) {
    g_test_init(&argc, &argv, NULL);
    g_test_add_func("/filters/supported", test_supported_rules);
    g_test_add_func("/filters/unsupported", test_unsupported_rules_are_skipped);
    g_test_add_func("/filters/comments", test_comments_and_empty_list);
    return g_test_run();
}
