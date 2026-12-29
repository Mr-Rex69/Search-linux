#include "element_rules.h"
#include "address.h"
#include <string.h>

/* A site is an exact web host, including www and any subdomain. Never use
 * the shortened display name as the identity of a saved preference. */
char *site_group_for_uri(const char *uri) {
    if (!address_is_web(uri)) return NULL;
    g_autoptr(GUri) parsed = g_uri_parse(uri, G_URI_FLAGS_ENCODED, NULL);
    if (!parsed || !g_uri_get_host(parsed) || !*g_uri_get_host(parsed)) return NULL;
    g_autofree char *host = g_ascii_strdown(g_uri_get_host(parsed), -1);
    if (strpbrk(host, "* \\\t\r\n/")) return NULL;
    g_autofree char *digest = g_compute_checksum_for_string(G_CHECKSUM_SHA256, host, -1);
    return g_strconcat("site-", digest, NULL);
}

gboolean element_selector_safe(const char *selector) {
    if (!selector || !*selector || strlen(selector) > 512 || !g_utf8_validate(selector, -1, NULL))
        return FALSE;
    if (strpbrk(selector, "{};@") || strstr(selector, "/*") || strstr(selector, "*/")) return FALSE;
    gboolean content = FALSE;
    for (const char *c = selector; *c; c = g_utf8_next_char(c)) {
        gunichar ch = g_utf8_get_char(c);
        if (g_unichar_iscntrl(ch)) return FALSE;
        if (!g_unichar_isspace(ch)) content = TRUE;
    }
    return content;
}

GStrv element_rules_read(GKeyFile *state, const char *group) {
    g_auto(GStrv) raw = group ? g_key_file_get_string_list(state, group, "hidden", NULL, NULL) : NULL;
    GPtrArray *rules = g_ptr_array_new_with_free_func(g_free);
    for (guint i = 0; raw && raw[i] && rules->len < 100; i++) {
        if (element_selector_safe(raw[i]) &&
            !g_ptr_array_find_with_equal_func(rules, raw[i], g_str_equal, NULL))
            g_ptr_array_add(rules, g_strdup(raw[i]));
    }
    g_ptr_array_add(rules, NULL);
    return (GStrv)g_ptr_array_free(rules, FALSE);
}

gboolean element_rule_add(GKeyFile *state, const char *group, const char *selector) {
    if (!group || !element_selector_safe(selector)) return FALSE;
    g_auto(GStrv) rules = element_rules_read(state, group);
    guint count = g_strv_length(rules);
    if (count >= 100 || g_strv_contains((const char *const *)rules, selector)) return FALSE;
    rules = g_renew(char *, rules, count + 2);
    rules[count] = g_strdup(selector);
    rules[count + 1] = NULL;
    g_key_file_set_string_list(state, group, "hidden", (const char *const *)rules, count + 1);
    return TRUE;
}

gboolean element_rule_remove(GKeyFile *state, const char *group, const char *selector) {
    if (!group) return FALSE;
    g_auto(GStrv) rules = element_rules_read(state, group);
    guint count = g_strv_length(rules);
    if (!count) return FALSE;
    if (!selector) return g_key_file_remove_key(state, group, "hidden", NULL);
    for (guint i = 0; i < count; i++) {
        if (!g_str_equal(rules[i], selector)) continue;
        g_free(rules[i]);
        memmove(rules + i, rules + i + 1, (count - i) * sizeof(char *));
        if (count == 1) g_key_file_remove_key(state, group, "hidden", NULL);
        else g_key_file_set_string_list(state, group, "hidden", (const char *const *)rules, count - 1);
        return TRUE;
    }
    return FALSE;
}

char *element_rules_css(GKeyFile *state, const char *group) {
    g_auto(GStrv) rules = element_rules_read(state, group);
    if (!rules[0]) return NULL;
    GString *css = g_string_new(NULL);
    for (guint i = 0; rules[i]; i++)
        g_string_append_printf(css, ":is(%s) { display: none !important; visibility: hidden !important; }\n",
                               rules[i]);
    return g_string_free(css, FALSE);
}
