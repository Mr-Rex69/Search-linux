#include "userscripts.h"
#include <string.h>

static gboolean userscript_pattern_is_valid(const char *pattern) {
    const char *authority = NULL;
    if (g_str_has_prefix(pattern, "http://")) authority = pattern + 7;
    else if (g_str_has_prefix(pattern, "https://")) authority = pattern + 8;
    else return FALSE;

    const char *path = strchr(authority, '/');
    if (!path || path == authority || strchr(path, '?') || strchr(path, '#') ||
        strchr(path, '\\')) return FALSE;
    for (const char *p = authority; p < path; p++) {
        if (g_ascii_isspace(*p) || *p == '@' || *p == '%' || *p == '[' || *p == ']')
            return FALSE;
    }

    const char *host_end = path;
    const char *port = memchr(authority, ':', (gsize)(host_end - authority));
    if (port) {
        if (port == authority || port + 1 == host_end) return FALSE;
        for (const char *p = port + 1; p < host_end; p++)
            if (!g_ascii_isdigit(*p)) return FALSE;
        host_end = port;
    }
    if (host_end == authority) return FALSE;
    gboolean has_host_char = FALSE;
    for (const char *p = authority; p < host_end; p++) {
        if (g_ascii_isalnum(*p) || *p == '.' || *p == '-') has_host_char = TRUE;
        else if (*p == '*' && p == authority &&
                 (p + 1 == host_end || p[1] == '.')) {
            /* A wildcard is allowed only as the complete host or leading label. */
        } else return FALSE;
    }
    if (!has_host_char && !(host_end - authority == 1 && authority[0] == '*'))
        return FALSE;
    for (const char *p = path; *p; p++) {
        if (g_ascii_isspace(*p) || *p == '\\') return FALSE;
    }
    return TRUE;
}

char **userscript_allow_list(const char *source) {
    GPtrArray *patterns = g_ptr_array_new_with_free_func(g_free);
    const char *line = source;
    while (line && *line) {
        const char *end = strchr(line, '\n');
        char *entry = g_strndup(line, end ? (gsize)(end - line) : strlen(line));
        g_strstrip(entry);
        if (g_str_has_prefix(entry, "// @match ")) {
            char *pattern = g_strdup(entry + 10);
            g_strstrip(pattern);
            if (g_str_has_prefix(pattern, "*://")) {
                char *http = g_strconcat("http://", pattern + 4, NULL);
                char *https = g_strconcat("https://", pattern + 4, NULL);
                if (userscript_pattern_is_valid(http) &&
                    userscript_pattern_is_valid(https)) {
                    g_ptr_array_add(patterns, http);
                    g_ptr_array_add(patterns, https);
                } else {
                    g_free(http);
                    g_free(https);
                }
                g_free(pattern);
            } else if (userscript_pattern_is_valid(pattern)) {
                g_ptr_array_add(patterns, pattern);
            } else {
                g_free(pattern);
            }
        }
        g_free(entry);
        line = end ? end + 1 : NULL;
    }
    if (!patterns->len) { g_ptr_array_unref(patterns); return NULL; }
    g_ptr_array_add(patterns, NULL);
    return (char **)g_ptr_array_free(patterns, FALSE);
}

