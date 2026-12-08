#include "filters.h"

#include <string.h>

static gboolean valid_domain_rule(const char *rule, gboolean *third_party,
                                  char **domain) {
    *third_party = FALSE;
    *domain = NULL;
    if (!g_str_has_prefix(rule, "||")) return FALSE;

    char *copy = g_strdup(rule + 2);
    char *option = strchr(copy, '$');
    if (option) {
        *option++ = '\0';
        if (g_strcmp0(option, "third-party") != 0) {
            g_free(copy);
            return FALSE;
        }
        *third_party = TRUE;
    }
    gsize length = strlen(copy);
    if (length < 3 || copy[length - 1] != '^') {
        g_free(copy);
        return FALSE;
    }
    copy[length - 1] = '\0';
    if (!*copy || copy[0] == '.' || copy[length - 2] == '.') {
        g_free(copy);
        return FALSE;
    }
    for (const char *p = copy; *p; p++) {
        if (!(g_ascii_isalnum(*p) || *p == '.' || *p == '-')) {
            g_free(copy);
            return FALSE;
        }
    }
    *domain = g_ascii_strdown(copy, -1);
    g_free(copy);
    return TRUE;
}

char *filters_convert_abp(const char *contents, FilterParseStats *stats) {
    FilterParseStats local = {0};
    if (!stats) stats = &local;
    stats->accepted = 0;
    stats->skipped = 0;

    GString *json = g_string_new("[");
    gboolean first = TRUE;
    char **lines = g_strsplit(contents ? contents : "", "\n", -1);
    for (gsize i = 0; lines[i]; i++) {
        char *line = g_strstrip(lines[i]);
        if (!*line || g_str_has_prefix(line, "!") ||
            g_str_has_prefix(line, "[") || g_str_has_prefix(line, "#"))
            continue;

        gboolean third_party = FALSE;
        char *domain = NULL;
        if (!valid_domain_rule(line, &third_party, &domain)) {
            stats->skipped++;
            continue;
        }

        char *escaped_domain = g_regex_escape_string(domain, -1);
        char *pattern = g_strdup_printf(
            "^https?://([^/]+\\\\.)?%s([/:?#]|$)", escaped_domain);
        char *json_pattern = g_strescape(pattern, NULL);
        if (!first) g_string_append_c(json, ',');
        g_string_append_printf(json,
            "{\"trigger\":{\"url-filter\":\"%s\"", json_pattern);
        if (third_party)
            g_string_append(json, ",\"load-type\":[\"third-party\"]");
        g_string_append(json,
            "},\"action\":{\"type\":\"block\"}}");
        first = FALSE;
        stats->accepted++;
        g_free(json_pattern);
        g_free(pattern);
        g_free(escaped_domain);
        g_free(domain);
    }
    g_string_append_c(json, ']');
    g_strfreev(lines);
    return g_string_free(json, FALSE);
}
