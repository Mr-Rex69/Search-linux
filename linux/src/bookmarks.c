#include "bookmarks.h"
#include <string.h>

BookmarkFolder *bookmark_folder_new(const char *name) {
    BookmarkFolder *folder = g_new0(BookmarkFolder, 1);
    folder->name = g_strdup(name && *name ? name : "Bookmarks");
    folder->urls = g_ptr_array_new_with_free_func(g_free);
    folder->titles = g_ptr_array_new_with_free_func(g_free);
    return folder;
}

void bookmark_folder_free(gpointer data) {
    BookmarkFolder *folder = data;
    if (!folder) return;
    g_free(folder->name);
    g_ptr_array_unref(folder->urls);
    g_ptr_array_unref(folder->titles);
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
            const char *title = j < folder->titles->len
                ? g_ptr_array_index(folder->titles, j) : url;
            char *escaped_title = g_markup_escape_text(title && *title ? title : url, -1);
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
                if (!folder_has_url(current, url)) {
                    char *title = raw_title ? html_unescape(raw_title) : g_strdup(url);
                    g_strstrip(title);
                    if (!*title) { g_free(title); title = g_strdup(url); }
                    g_ptr_array_add(current->urls, g_strdup(url));
                    g_ptr_array_add(current->titles, title);
                }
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

static char **folder_names(GKeyFile *state, gsize *count) {
    return g_key_file_get_string_list(state, "bookmark-folders", "names", count, NULL);
}
static gboolean folder_name_exists(char **names, gsize count, const char *name) {
    for (gsize i = 0; names && i < count; i++)
        if (g_ascii_strcasecmp(names[i], name) == 0) return TRUE;
    return FALSE;
}
static void set_folder_names(GKeyFile *state, GPtrArray *names) {
    g_ptr_array_add(names, NULL);
    g_key_file_set_string_list(state, "bookmark-folders", "names",
        (const gchar * const *)names->pdata, names->len - 1);
}
static char *folder_group_name(const char *name) {
    char *hash = g_compute_checksum_for_string(G_CHECKSUM_SHA256, name, -1);
    char *group = g_strdup_printf("bookmark-folder-%s", hash);
    g_free(hash);
    return group;
}
gboolean bookmark_folder_rename(GKeyFile *state, const char *old_name,
                                const char *new_name, GError **error) {
    char *clean = g_strdup(new_name ? new_name : "");
    g_strstrip(clean);
    if (!state || !old_name || !*old_name || !*clean) {
        g_set_error_literal(error, G_MARKUP_ERROR, G_MARKUP_ERROR_INVALID_CONTENT,
                            "Folder names cannot be empty");
        g_free(clean); return FALSE;
    }
    if (g_ascii_strcasecmp(old_name, "Bookmarks") == 0) {
        g_set_error_literal(error, G_MARKUP_ERROR, G_MARKUP_ERROR_INVALID_CONTENT,
                            "The default Bookmarks folder cannot be renamed");
        g_free(clean); return FALSE;
    }
    gsize count = 0;
    char **names = folder_names(state, &count);
    if (!folder_name_exists(names, count, old_name)) {
        g_set_error_literal(error, G_MARKUP_ERROR, G_MARKUP_ERROR_INVALID_CONTENT,
                            "Bookmark folder was not found");
        g_strfreev(names); g_free(clean); return FALSE;
    }
    if (folder_name_exists(names, count, clean)) {
        g_set_error_literal(error, G_MARKUP_ERROR, G_MARKUP_ERROR_INVALID_CONTENT,
                            "A folder with that name already exists");
        g_strfreev(names); g_free(clean); return FALSE;
    }
    char *old_group = folder_group_name(old_name);
    char *new_group = folder_group_name(clean);
    gsize url_count = 0;
    char **urls = g_key_file_get_string_list(state, old_group, "items", &url_count, NULL);
    if (url_count)
        g_key_file_set_string_list(state, new_group, "items",
            (const gchar * const *)urls, url_count);
    gsize title_count = 0;
    char **titles = g_key_file_get_string_list(state, old_group, "titles", &title_count, NULL);
    if (title_count)
        g_key_file_set_string_list(state, new_group, "titles",
            (const gchar * const *)titles, title_count);
    g_key_file_remove_group(state, old_group, NULL);
    GPtrArray *updated = g_ptr_array_new_with_free_func(g_free);
    for (gsize i = 0; i < count; i++)
        g_ptr_array_add(updated, g_strdup(g_strcmp0(names[i], old_name) == 0 ? clean : names[i]));
    set_folder_names(state, updated);
    g_ptr_array_unref(updated); g_strfreev(urls); g_strfreev(titles); g_strfreev(names);
    g_free(old_group); g_free(new_group); g_free(clean);
    return TRUE;
}
gboolean bookmark_folder_delete(GKeyFile *state, const char *name, GError **error) {
    if (!state || !name || !*name || g_ascii_strcasecmp(name, "Bookmarks") == 0) {
        g_set_error_literal(error, G_MARKUP_ERROR, G_MARKUP_ERROR_INVALID_CONTENT,
                            "The default Bookmarks folder cannot be deleted");
        return FALSE;
    }
    gsize count = 0;
    char **names = folder_names(state, &count);
    if (!folder_name_exists(names, count, name)) {
        g_set_error_literal(error, G_MARKUP_ERROR, G_MARKUP_ERROR_INVALID_CONTENT,
                            "Bookmark folder was not found");
        g_strfreev(names); return FALSE;
    }
    char *source_group = folder_group_name(name);
    char *default_group = folder_group_name("Bookmarks");
    gsize source_count = 0, default_count = 0;
    char **source_urls = g_key_file_get_string_list(state, source_group, "items", &source_count, NULL);
    char **default_urls = g_key_file_get_string_list(state, default_group, "items", &default_count, NULL);
    gsize source_title_count = 0, default_title_count = 0;
    char **source_titles = g_key_file_get_string_list(state, source_group, "titles", &source_title_count, NULL);
    char **default_titles = g_key_file_get_string_list(state, default_group, "titles", &default_title_count, NULL);
    GPtrArray *merged = g_ptr_array_new_with_free_func(g_free);
    GPtrArray *merged_titles = g_ptr_array_new_with_free_func(g_free);
    for (gsize i = 0; i < default_count; i++) {
        g_ptr_array_add(merged, g_strdup(default_urls[i]));
        g_ptr_array_add(merged_titles, g_strdup(i < default_title_count && default_titles[i]
            ? default_titles[i] : default_urls[i]));
    }
    for (gsize i = 0; i < source_count; i++) {
        gboolean duplicate = FALSE;
        for (guint j = 0; j < merged->len; j++)
            if (g_strcmp0(g_ptr_array_index(merged, j), source_urls[i]) == 0) duplicate = TRUE;
        if (!duplicate) {
            g_ptr_array_add(merged, g_strdup(source_urls[i]));
            g_ptr_array_add(merged_titles, g_strdup(i < source_title_count && source_titles[i]
                ? source_titles[i] : source_urls[i]));
        }
    }
    if (merged->len) {
        g_key_file_set_string_list(state, default_group, "items",
            (const gchar * const *)merged->pdata, merged->len);
        g_key_file_set_string_list(state, default_group, "titles",
            (const gchar * const *)merged_titles->pdata, merged_titles->len);
    } else {
        g_key_file_remove_key(state, default_group, "items", NULL);
        g_key_file_remove_key(state, default_group, "titles", NULL);
    }
    g_key_file_remove_group(state, source_group, NULL);
    GPtrArray *updated = g_ptr_array_new_with_free_func(g_free);
    for (gsize i = 0; i < count; i++)
        if (g_strcmp0(names[i], name) != 0) g_ptr_array_add(updated, g_strdup(names[i]));
    set_folder_names(state, updated);
    g_ptr_array_unref(updated); g_ptr_array_unref(merged); g_ptr_array_unref(merged_titles);
    g_strfreev(source_urls); g_strfreev(default_urls);
    g_strfreev(source_titles); g_strfreev(default_titles); g_strfreev(names);
    g_free(source_group); g_free(default_group);
    return TRUE;
}

static char *entry_folder_group(const char *name) {
    char *hash = g_compute_checksum_for_string(G_CHECKSUM_SHA256, name, -1);
    char *group = g_strdup_printf("bookmark-folder-%s", hash);
    g_free(hash);
    return group;
}
static gboolean entry_has_url(char **items, gsize count, const char *url) {
    for (gsize i = 0; items && i < count; i++)
        if (g_strcmp0(items[i], url) == 0) return TRUE;
    return FALSE;
}
gboolean bookmark_entry_update(GKeyFile *state, const char *folder,
                               const char *old_url, const char *new_url,
                               GError **error) {
    if (!state || !folder || !*folder || !old_url || !*old_url ||
        !new_url || !bookmark_url_allowed(new_url)) {
        g_set_error_literal(error, G_MARKUP_ERROR, G_MARKUP_ERROR_INVALID_CONTENT,
                            "Enter a valid HTTP, HTTPS, or local file bookmark URL");
        return FALSE;
    }
    char *group = entry_folder_group(folder);
    gsize count = 0;
    char **items = g_key_file_get_string_list(state, group, "items", &count, NULL);
    gboolean found = FALSE;
    for (gsize i = 0; items && i < count; i++)
        if (g_strcmp0(items[i], old_url) == 0) found = TRUE;
    if (!found || (g_strcmp0(old_url, new_url) != 0 &&
                   entry_has_url(items, count, new_url))) {
        g_set_error_literal(error, G_MARKUP_ERROR, G_MARKUP_ERROR_INVALID_CONTENT,
            !found ? "Bookmark was not found" : "That URL is already in this folder");
        g_strfreev(items); g_free(group); return FALSE;
    }
    for (gsize i = 0; i < count; i++)
        if (g_strcmp0(items[i], old_url) == 0) {
            g_free(items[i]); items[i] = g_strdup(new_url); break;
        }
    g_key_file_set_string_list(state, group, "items",
                               (const gchar * const *)items, count);
    g_strfreev(items); g_free(group);
    return TRUE;
}
gboolean bookmark_entry_move(GKeyFile *state, const char *source_folder,
                             const char *destination_folder, const char *url,
                             GError **error) {
    if (!state || !source_folder || !*source_folder ||
        !destination_folder || !*destination_folder || !url || !*url) {
        g_set_error_literal(error, G_MARKUP_ERROR, G_MARKUP_ERROR_INVALID_CONTENT,
                            "A source folder, destination folder, and URL are required");
        return FALSE;
    }
    if (g_strcmp0(source_folder, destination_folder) == 0) return TRUE;
    char *source = entry_folder_group(source_folder);
    char *destination = entry_folder_group(destination_folder);
    gsize source_count = 0, destination_count = 0;
    char **source_items = g_key_file_get_string_list(state, source, "items",
                                                       &source_count, NULL);
    char **destination_items = g_key_file_get_string_list(state, destination,
        "items", &destination_count, NULL);
    gsize source_title_count = 0, destination_title_count = 0;
    char **source_titles = g_key_file_get_string_list(state, source, "titles", &source_title_count, NULL);
    char **destination_titles = g_key_file_get_string_list(state, destination, "titles", &destination_title_count, NULL);
    gboolean found = entry_has_url(source_items, source_count, url);
    if (!found) {
        g_set_error_literal(error, G_MARKUP_ERROR, G_MARKUP_ERROR_INVALID_CONTENT,
                            "Bookmark was not found in its source folder");
        g_strfreev(source_items); g_strfreev(destination_items);
        g_strfreev(source_titles); g_strfreev(destination_titles);
        g_free(source); g_free(destination); return FALSE;
    }
    if (!entry_has_url(destination_items, destination_count, url)) {
        GPtrArray *merged = g_ptr_array_new_with_free_func(g_free);
        GPtrArray *merged_titles = g_ptr_array_new_with_free_func(g_free);
        for (gsize i = 0; i < destination_count; i++) {
            g_ptr_array_add(merged, g_strdup(destination_items[i]));
            g_ptr_array_add(merged_titles, g_strdup(i < destination_title_count && destination_titles[i]
                ? destination_titles[i] : destination_items[i]));
        }
        guint source_index = 0;
        for (gsize i = 0; i < source_count; i++)
            if (g_strcmp0(source_items[i], url) == 0) { source_index = (guint)i; break; }
        g_ptr_array_add(merged, g_strdup(url));
        g_ptr_array_add(merged_titles, g_strdup(source_index < source_title_count && source_titles[source_index]
            ? source_titles[source_index] : url));
        g_key_file_set_string_list(state, destination, "items",
            (const gchar * const *)merged->pdata, merged->len);
        g_key_file_set_string_list(state, destination, "titles",
            (const gchar * const *)merged_titles->pdata, merged_titles->len);
        g_ptr_array_unref(merged); g_ptr_array_unref(merged_titles);
    }
    GPtrArray *remaining = g_ptr_array_new_with_free_func(g_free);
    for (gsize i = 0; i < source_count; i++)
        if (g_strcmp0(source_items[i], url) != 0)
            g_ptr_array_add(remaining, g_strdup(source_items[i]));
    GPtrArray *remaining_titles = g_ptr_array_new_with_free_func(g_free);
    for (gsize i = 0; i < source_count; i++)
        if (g_strcmp0(source_items[i], url) != 0)
            g_ptr_array_add(remaining_titles, g_strdup(i < source_title_count && source_titles[i]
                ? source_titles[i] : source_items[i]));
    if (remaining->len) {
        g_key_file_set_string_list(state, source, "items",
            (const gchar * const *)remaining->pdata, remaining->len);
        g_key_file_set_string_list(state, source, "titles",
            (const gchar * const *)remaining_titles->pdata, remaining_titles->len);
    } else {
        g_key_file_remove_key(state, source, "items", NULL);
        g_key_file_remove_key(state, source, "titles", NULL);
    }
    g_ptr_array_unref(remaining); g_ptr_array_unref(remaining_titles);
    g_strfreev(source_items); g_strfreev(destination_items);
    g_strfreev(source_titles); g_strfreev(destination_titles);
    g_free(source); g_free(destination);
    return TRUE;
}

gboolean bookmark_entry_set_title(GKeyFile *state, const char *folder,
                                  const char *url, const char *title,
                                  GError **error) {
    if (!state || !folder || !*folder || !url || !*url || !title ||
        !g_utf8_validate(title, -1, NULL)) {
        g_set_error_literal(error, G_MARKUP_ERROR, G_MARKUP_ERROR_INVALID_CONTENT,
                            "A valid bookmark title is required");
        return FALSE;
    }
    char *group = entry_folder_group(folder);
    gsize url_count = 0, title_count = 0;
    char **urls = g_key_file_get_string_list(state, group, "items", &url_count, NULL);
    char **titles = g_key_file_get_string_list(state, group, "titles", &title_count, NULL);
    gint index = -1;
    for (gsize i = 0; urls && i < url_count; i++)
        if (g_strcmp0(urls[i], url) == 0) { index = (gint)i; break; }
    if (index < 0) {
        g_set_error_literal(error, G_MARKUP_ERROR, G_MARKUP_ERROR_INVALID_CONTENT,
                            "Bookmark was not found");
        g_strfreev(urls); g_strfreev(titles); g_free(group); return FALSE;
    }
    GPtrArray *updated = g_ptr_array_new_with_free_func(g_free);
    for (gsize i = 0; i < url_count; i++) {
        const char *existing = i < title_count && titles[i] && *titles[i]
            ? titles[i] : urls[i];
        g_ptr_array_add(updated, g_strdup((gint)i == index ? title : existing));
    }
    g_key_file_set_string_list(state, group, "titles",
        (const gchar * const *)updated->pdata, updated->len);
    g_ptr_array_unref(updated); g_strfreev(urls); g_strfreev(titles); g_free(group);
    return TRUE;
}

typedef struct {
    char *url;
    char *title;
} BookmarkSortItem;

static void bookmark_sort_item_free(gpointer data) {
    BookmarkSortItem *item = data;
    if (!item) return;
    g_free(item->url);
    g_free(item->title);
    g_free(item);
}

static gint bookmark_sort_compare(gconstpointer a, gconstpointer b,
                                  gpointer user_data) {
    const BookmarkSortItem *left = *(BookmarkSortItem * const *)a;
    const BookmarkSortItem *right = *(BookmarkSortItem * const *)b;
    guint mode = GPOINTER_TO_UINT(user_data);
    const char *left_value = mode < 2 ? left->title : left->url;
    const char *right_value = mode < 2 ? right->title : right->url;
    char *left_folded = g_utf8_casefold(left_value ? left_value : "", -1);
    char *right_folded = g_utf8_casefold(right_value ? right_value : "", -1);
    gint result = g_utf8_collate(left_folded, right_folded);
    g_free(left_folded);
    g_free(right_folded);
    return (mode == 1 || mode == 3) ? -result : result;
}


gboolean bookmark_entry_reorder(GKeyFile *state, const char *folder,
                                const char *url, gint offset, GError **error) {
    if (!state || !folder || !*folder || !url || !*url ||
        (offset != -1 && offset != 1)) {
        g_set_error_literal(error, G_MARKUP_ERROR, G_MARKUP_ERROR_INVALID_CONTENT,
                            "A bookmark, folder, and one-step direction are required");
        return FALSE;
    }
    char *group = entry_folder_group(folder);
    gsize url_count = 0, title_count = 0;
    char **urls = g_key_file_get_string_list(state, group, "items", &url_count, NULL);
    char **titles = g_key_file_get_string_list(state, group, "titles", &title_count, NULL);
    gssize index = -1;
    for (gsize i = 0; urls && i < url_count; i++)
        if (g_strcmp0(urls[i], url) == 0) { index = (gssize)i; break; }
    gssize target = index + offset;
    if (index < 0 || target < 0 || target >= (gssize)url_count) {
        g_set_error_literal(error, G_MARKUP_ERROR, G_MARKUP_ERROR_INVALID_CONTENT,
            index < 0 ? "Bookmark was not found" : "Bookmark is already at that boundary");
        g_strfreev(urls); g_strfreev(titles); g_free(group);
        return FALSE;
    }
    char *url_swap = urls[index];
    urls[index] = urls[target];
    urls[target] = url_swap;
    if (title_count) {
        const char *left = index < (gssize)title_count && titles[index]
            ? titles[index] : urls[target];
        const char *right = target < (gssize)title_count && titles[target]
            ? titles[target] : urls[index];
        char *left_copy = g_strdup(left);
        char *right_copy = g_strdup(right);
        if (index < (gssize)title_count) {
            g_free(titles[index]); titles[index] = right_copy;
        } else g_free(right_copy);
        if (target < (gssize)title_count) {
            g_free(titles[target]); titles[target] = left_copy;
        } else g_free(left_copy);
    }
    g_key_file_set_string_list(state, group, "items",
                               (const gchar * const *)urls, url_count);
    if (title_count)
        g_key_file_set_string_list(state, group, "titles",
                                   (const gchar * const *)titles, title_count);
    g_key_file_set_integer(state, group, "sort-mode", 0);
    g_strfreev(urls); g_strfreev(titles); g_free(group);
    return TRUE;
}

gboolean bookmark_folder_sort(GKeyFile *state, const char *folder, guint mode,
                              GError **error) {
    if (!state || !folder || !*folder || mode > 3) {
        g_set_error_literal(error, G_MARKUP_ERROR, G_MARKUP_ERROR_INVALID_CONTENT,
                            "Choose a valid bookmark folder and sort order");
        return FALSE;
    }
    char *group = entry_folder_group(folder);
    gsize url_count = 0, title_count = 0;
    char **urls = g_key_file_get_string_list(state, group, "items", &url_count, NULL);
    char **titles = g_key_file_get_string_list(state, group, "titles", &title_count, NULL);
    GPtrArray *items = g_ptr_array_new_with_free_func(bookmark_sort_item_free);
    for (gsize i = 0; i < url_count; i++) {
        BookmarkSortItem *item = g_new0(BookmarkSortItem, 1);
        item->url = g_strdup(urls[i]);
        item->title = g_strdup(i < title_count && titles[i] && *titles[i]
            ? titles[i] : urls[i]);
        g_ptr_array_add(items, item);
    }
    g_ptr_array_sort_with_data(items, bookmark_sort_compare, GUINT_TO_POINTER(mode));
    if (items->len) {
        GPtrArray *sorted_urls = g_ptr_array_new_with_free_func(g_free);
        GPtrArray *sorted_titles = g_ptr_array_new_with_free_func(g_free);
        for (guint i = 0; i < items->len; i++) {
            BookmarkSortItem *item = g_ptr_array_index(items, i);
            g_ptr_array_add(sorted_urls, g_strdup(item->url));
            g_ptr_array_add(sorted_titles, g_strdup(item->title));
        }
        g_key_file_set_string_list(state, group, "items",
            (const gchar * const *)sorted_urls->pdata, sorted_urls->len);
        g_key_file_set_string_list(state, group, "titles",
            (const gchar * const *)sorted_titles->pdata, sorted_titles->len);
        g_key_file_set_integer(state, group, "sort-mode", (gint)mode + 1);
        g_ptr_array_unref(sorted_urls);
        g_ptr_array_unref(sorted_titles);
    }
    g_ptr_array_unref(items);
    g_strfreev(urls);
    g_strfreev(titles);
    g_free(group);
    return TRUE;
}
