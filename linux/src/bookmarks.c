#include "bookmarks.h"
#include <string.h>

BookmarkFolder *bookmark_folder_new(const char *name) {
    BookmarkFolder *folder = g_new0(BookmarkFolder, 1);
    folder->name = g_strdup(name && *name ? name : "Bookmarks");
    folder->urls = g_ptr_array_new_with_free_func(g_free);
    return folder;
}

void bookmark_folder_free(gpointer data) {
    BookmarkFolder *folder = data;
    if (!folder) return;
    g_free(folder->name);
    g_ptr_array_unref(folder->urls);
    g_free(folder);
}

static char *html_unescape(const char *text) {
    const struct { const char *entity; const char *value; } entities[] = {
        {"&quot;", "\""}, {"&#39;", "'"}, {"&apos;", "'"},
        {"&lt;", "<"}, {"&gt;", ">"}, {"&amp;", "&"}, {NULL, NULL}
    };
    char *decoded = g_strdup(text ? text : "");
    for (guint i = 0; entities[i].entity; i++) {
        char **parts = g_strsplit(decoded, entities[i].entity, -1);
        char *joined = g_strjoinv(entities[i].value, parts);
        g_strfreev(parts);
        g_free(decoded);
        decoded = joined;
    }
    return decoded;
}

static gboolean bookmark_url_allowed(const char *url) {
    char *scheme = g_uri_parse_scheme(url);
    gboolean web = scheme &&
        (g_ascii_strcasecmp(scheme, "http") == 0 ||
         g_ascii_strcasecmp(scheme, "https") == 0);
    gboolean file = scheme && g_ascii_strcasecmp(scheme, "file") == 0;
    gboolean allowed = FALSE;
    if (web) {
        GError *error = NULL;
        GUri *uri = g_uri_parse(url, G_URI_FLAGS_NONE, &error);
        allowed = uri && g_uri_get_host(uri) && *g_uri_get_host(uri) &&
                  !g_uri_get_userinfo(uri);
        if (uri) g_uri_unref(uri);
        g_clear_error(&error);
    } else if (file) {
        allowed = g_str_has_prefix(url, "file:///");
    }
    g_free(scheme);
    return allowed;
}

static gboolean folder_has_url(BookmarkFolder *folder, const char *url) {
    for (guint i = 0; i < folder->urls->len; i++)
        if (g_strcmp0(g_ptr_array_index(folder->urls, i), url) == 0)
            return TRUE;
    return FALSE;
}

char *bookmark_html_export(GPtrArray *folders) {
    GString *html = g_string_new(
        "<!DOCTYPE NETSCAPE-Bookmark-file-1>\n"
        "<META HTTP-EQUIV=\"Content-Type\" CONTENT=\"text/html; charset=UTF-8\">\n"
        "<TITLE>Bookmarks</TITLE>\n<H1>Bookmarks</H1>\n");
    for (guint i = 0; folders && i < folders->len; i++) {
        BookmarkFolder *folder = g_ptr_array_index(folders, i);
        char *escaped_name = g_markup_escape_text(folder->name, -1);
        g_string_append_printf(html, "<H3>%s</H3>\n<DL><p>\n", escaped_name);
        g_free(escaped_name);
        for (guint j = 0; j < folder->urls->len; j++) {
            const char *url = g_ptr_array_index(folder->urls, j);
            if (!bookmark_url_allowed(url)) continue;
            char *escaped_url = g_markup_escape_text(url, -1);
            char *escaped_title = g_markup_escape_text(url, -1);
            g_string_append_printf(html, "<DT><A HREF=\"%s\">%s</A>\n",
                                   escaped_url, escaped_title);
            g_free(escaped_url);
            g_free(escaped_title);
        }
        g_string_append(html, "</DL><p>\n");
    }
    return g_string_free(html, FALSE);
}

GPtrArray *bookmark_html_import(const char *html, GError **error) {
    if (!html || !g_utf8_validate(html, -1, NULL)) {
        g_set_error_literal(error, G_MARKUP_ERROR, G_MARKUP_ERROR_INVALID_CONTENT,
                            "Bookmark file is empty or is not valid UTF-8");
        return NULL;
    }
    GPtrArray *folders = g_ptr_array_new_with_free_func(bookmark_folder_free);
    GRegex *tokens = g_regex_new(
        "(?is)<H3\\b[^>]*>(.*?)</H3>|<A\\b[^>]*\\bHREF\\s*=\\s*[\"']([^\"']+)[\"'][^>]*>(.*?)</A>",
        G_REGEX_OPTIMIZE, 0, error);
    if (!tokens) {
        g_ptr_array_unref(folders);
        return NULL;
    }
    BookmarkFolder *current = NULL;
    GMatchInfo *match = NULL;
    g_regex_match(tokens, html, 0, &match);
    while (g_match_info_matches(match)) {
        char *heading = g_match_info_fetch(match, 1);
        if (heading && *heading) {
            char *decoded = html_unescape(heading);
            char *name = g_strstrip(decoded);
            if (*name) {
                current = NULL;
                for (guint i = 0; i < folders->len; i++) {
                    BookmarkFolder *candidate = g_ptr_array_index(folders, i);
                    if (g_strcmp0(candidate->name, name) == 0) {
                        current = candidate;
                        break;
                    }
                }
                if (!current) {
                    current = bookmark_folder_new(name);
                    g_ptr_array_add(folders, current);
                }
            }
            g_free(decoded);
        } else {
            char *raw_url = g_match_info_fetch(match, 2);
            char *raw_title = g_match_info_fetch(match, 3);
            char *url = raw_url ? html_unescape(raw_url) : NULL;
            if (url && bookmark_url_allowed(url)) {
                if (!current) {
                    current = bookmark_folder_new("Bookmarks");
                    g_ptr_array_add(folders, current);
                }
                if (!folder_has_url(current, url))
                    g_ptr_array_add(current->urls, g_strdup(url));
            }
            g_free(url);
            g_free(raw_url);
            g_free(raw_title);
        }
        g_free(heading);
        g_match_info_next(match, NULL);
    }
    g_match_info_free(match);
    g_regex_unref(tokens);
    if (!folders->len) {
        g_ptr_array_unref(folders);
        g_set_error_literal(error, G_MARKUP_ERROR, G_MARKUP_ERROR_INVALID_CONTENT,
                            "No supported bookmarks were found in this file");
        return NULL;
    }
    return folders;
}
