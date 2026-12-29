#include "element_rules.h"
#include <string.h>

static void exact_host(void) {
    g_autofree char *one = site_group_for_uri("https://EXAMPLE.org/path?query");
    g_autofree char *two = site_group_for_uri("http://example.org:8080/");
    g_autofree char *three = site_group_for_uri("https://www.example.org/");
    g_autofree char *four = site_group_for_uri("https://sub.example.org/");
    g_assert_nonnull(one);
    g_assert_cmpstr(one, ==, two);
    g_assert_cmpstr(one, !=, three);
    g_assert_cmpstr(one, !=, four);
    g_assert_null(site_group_for_uri("file:///tmp/test"));
    g_assert_null(site_group_for_uri("about:blank"));
    g_assert_null(site_group_for_uri("https://*.example.org"));
}

static void safe_selectors(void) {
    g_assert_true(element_selector_safe("div > .banner:nth-of-type(2)"));
    g_assert_true(element_selector_safe("#dialog[aria-label='Information']"));
    const char *bad[] = {"", "   ", "a{color:red}", "@import '//external.test/'", "x; y",
                         ".panel/*", "foo\\\nbar", "\x01"};
    for (guint i = 0; i < G_N_ELEMENTS(bad); i++) g_assert_false(element_selector_safe(bad[i]));
    g_autofree char *long_selector = g_strnfill(513, 'a');
    g_assert_false(element_selector_safe(long_selector));
}

static void add_and_undo(void) {
    g_autoptr(GKeyFile) state = g_key_file_new();
    g_assert_true(element_rule_add(state, "site", "#promo"));
    g_assert_false(element_rule_add(state, "site", "#promo"));
    g_assert_true(element_rule_add(state, "site", "main > aside"));
    g_assert_false(element_rule_add(state, NULL, "body"));
    g_autofree char *sheet = element_rules_css(state, "site");
    g_assert_nonnull(strstr(sheet, "#promo"));
    g_assert_nonnull(strstr(sheet, "main > aside"));
    g_assert_null(element_rules_css(state, "other"));
    g_assert_true(element_rule_remove(state, "site", "#promo"));
    g_auto(GStrv) names = element_rules_read(state, "site");
    g_assert_cmpuint(g_strv_length(names), ==, 1);
    g_assert_cmpstr(names[0], ==, "main > aside");
    g_assert_true(element_rule_remove(state, "site", NULL));
    g_assert_null(element_rules_css(state, "site"));
    g_assert_false(element_rule_remove(state, "site", NULL));
}

int main(int argc, char **argv) {
    g_test_init(&argc, &argv, NULL);
    g_test_add_func("/elements/host", exact_host);
    g_test_add_func("/elements/safe", safe_selectors);
    g_test_add_func("/elements/rules", add_and_undo);
    return g_test_run();
}
