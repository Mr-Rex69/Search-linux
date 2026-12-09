#include "userscripts.h"
#include <string.h>

static gboolean userscript_host_is_valid(const char *host, gsize length) {
    if (length == 1 && host[0] == '*') return TRUE;
    if (length > 2 && host[0] == '*' && host[1] == '.') {
        host += 2;
        length -= 2;
    } else if (memchr(host, '*', length)) {
        return FALSE;
    }

    if (!length || host[0] == '.' || host[length - 1] == '.') return FALSE;
    gsize label_start = 0;
    for (gsize i = 0; i <= length; i++) {
        if (i < length && host[i] != '.') {
            if (!g_ascii_isalnum(host[i]) && host[i] != '-') return FALSE;
            continue;
        }
        gsize label_length = i - label_start;
        if (!label_length || host[label_start] == '-' || host[i - 1] == '-')
            return FALSE;
        label_start = i + 1;
    }
    return TRUE;
}

static gboolean userscript_pattern_is_valid(const char *pattern) {
    const char *authority = NULL;
    if (g_str_has_prefix(pattern, "http://")) authority = pattern + 7;
    else if (g_str_has_prefix(pattern, "https://")) authority = pattern + 8;
    else return FALSE;

    const char *path = strchr(authority, '/');
    if (!path || path == authority || strchr(path, '?') || strchr(path, '#') ||
        strchr(path, 92)) return FALSE;
    for (const char *p = authority; p < path; p++) {
        if (g_ascii_isspace(*p) || *p == '@' || *p == '%' || *p == '[' || *p == ']')
            return FALSE;
    }

    const char *host_end = path;
    const char *port = memchr(authority, ':', (gsize)(host_end - authority));
    if (port) {
        if (port == authority || port + 1 == host_end) return FALSE;
        guint64 port_number = 0;
        for (const char *p = port + 1; p < host_end; p++) {
            if (!g_ascii_isdigit(*p)) return FALSE;
            port_number = port_number * 10 + (guint)(*p - '0');
            if (port_number > 65535) return FALSE;
        }
        if (port_number == 0) return FALSE;
        host_end = port;
    }
    if (!userscript_host_is_valid(authority, (gsize)(host_end - authority)))
        return FALSE;

    for (const char *p = path; *p; p++) {
        if (g_ascii_isspace(*p) || *p == 92) return FALSE;
    }
    return TRUE;
}

static char **userscript_patterns(const char *source, const char *metadata_key) {
    if (!source || !metadata_key) return NULL;
    char *prefix = g_strdup_printf("// @%s ", metadata_key);
    GPtrArray *patterns = g_ptr_array_new_with_free_func(g_free);
    const char *line = source;
    while (*line) {
        const char *end = strchr(line, '\n');
        char *entry = g_strndup(line, end ? (gsize)(end - line) : strlen(line));
        g_strstrip(entry);
        if (g_str_has_prefix(entry, prefix)) {
            char *pattern = g_strdup(entry + strlen(prefix));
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
        if (!end) break;
        line = end + 1;
    }
    g_free(prefix);
    if (!patterns->len) {
        g_ptr_array_unref(patterns);
        return NULL;
    }
    g_ptr_array_add(patterns, NULL);
    return (char **)g_ptr_array_free(patterns, FALSE);
}

char **userscript_allow_list(const char *source) {
    return userscript_patterns(source, "match");
}

char **userscript_block_list(const char *source) {
    return userscript_patterns(source, "exclude");
}

char *userscript_metadata_value(const char *source, const char *key) {
    if (!source || !key || !*key || strchr(key, ' ')) return NULL;
    char *prefix = g_strdup_printf("// @%s ", key);
    const char *line = source;
    while (*line) {
        const char *end = strchr(line, '\n');
        char *entry = g_strndup(line, end ? (gsize)(end - line) : strlen(line));
        g_strstrip(entry);
        if (g_str_has_prefix(entry, prefix)) {
            char *value = g_strdup(entry + strlen(prefix));
            g_strstrip(value);
            g_free(entry);
            g_free(prefix);
            if (!*value) { g_free(value); return NULL; }
            return value;
        }
        g_free(entry);
        if (!end) break;
        line = end + 1;
    }
    g_free(prefix);
    return NULL;
}



gboolean userscript_source_is_valid(const char *source, gsize length) {
    const gsize maximum_size = 2 * 1024 * 1024;
    if (!source || length == 0 || length > maximum_size) return FALSE;
    if (memchr(source, '\\0', length) != NULL) return FALSE;
    return g_utf8_validate(source, (gssize)length, NULL);
}

char **userscript_metadata_values(const char *source, const char *key) {
    if (!source || !key || !*key || strchr(key, ' ')) return NULL;
    char *prefix = g_strdup_printf("// @%s ", key);
    GPtrArray *values = g_ptr_array_new_with_free_func(g_free);
    const char *line = source;
    while (*line) {
        const char *end = strchr(line, '\n');
        char *entry = g_strndup(line, end ? (gsize)(end - line) : strlen(line));
        g_strstrip(entry);
        if (g_str_has_prefix(entry, prefix)) {
            char *value = g_strdup(entry + strlen(prefix));
            g_strstrip(value);
            if (*value) g_ptr_array_add(values, value);
            else g_free(value);
        }
        g_free(entry);
        if (!end) break;
        line = end + 1;
    }
    g_free(prefix);
    if (!values->len) {
        g_ptr_array_unref(values);
        return NULL;
    }
    g_ptr_array_add(values, NULL);
    return (char **)g_ptr_array_free(values, FALSE);
}

UserScriptRunAt userscript_run_at(const char *source) {
    if (!source) return USERSCRIPT_RUN_AT_DOCUMENT_END;
    const char *line = source;
    while (*line) {
        const char *end = strchr(line, '\n');
        char *entry = g_strndup(line, end ? (gsize)(end - line) : strlen(line));
        g_strstrip(entry);
        if (g_str_has_prefix(entry, "// @run-at ")) {
            char *value = g_strdup(entry + 11);
            g_strstrip(value);
            gboolean start = g_strcmp0(value, "document-start") == 0;
            g_free(value);
            g_free(entry);
            return start ? USERSCRIPT_RUN_AT_DOCUMENT_START
                         : USERSCRIPT_RUN_AT_DOCUMENT_END;
        }
        g_free(entry);
        if (!end) break;
        line = end + 1;
    }
    return USERSCRIPT_RUN_AT_DOCUMENT_END;
}
