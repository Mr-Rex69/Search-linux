#include "home_tiles.h"
#include "address.h"
#include "bookmarks.h"

#include <string.h>

static char *home_group(GKeyFile *state, gboolean create) {
    gsize count = 0;
    g_auto(GStrv) names = g_key_file_get_string_list(state, "bookmark-folders", "names", &count, NULL);
    for (gsize i = 0; i < count; i++) {
        g_autofree char *name = g_strdup(names[i]);
        if (g_ascii_strcasecmp(g_strstrip(name), "Home") == 0) return bookmark_group_name(names[i]);
    }
    if (!create) return NULL;
    g_autofree const char **updated = g_new(const char *, count + 2);
    for (gsize i = 0; i < count; i++) updated[i] = names[i];
    if (!count) updated[count++] = "Bookmarks";
    updated[count++] = "Home";
    g_key_file_set_string_list(state, "bookmark-folders", "names", updated, count);
    return bookmark_group_name("Home");
}

static void free_tile(gpointer data) {
    HomeTile *tile = data;
    g_free(tile->source);
    g_free(tile->uri);
    g_free(tile->name);
    g_free(tile);
}

static char *clean_name(const char *name, const char *uri) {
    GString *out = g_string_new(NULL);
    gboolean space = FALSE;
    guint length = 0;
    for (const char *p = name; p && *p && length < HOME_TILE_NAME_LIMIT; p = g_utf8_next_char(p)) {
        gunichar c = g_utf8_get_char_validated(p, -1);
        if (c == (gunichar)-1 || c == (gunichar)-2) break;
        if (c == 0x200e || c == 0x200f || (c >= 0x202a && c <= 0x202e) ||
            (c >= 0x2066 && c <= 0x2069)) continue;
        if (g_unichar_isspace(c) || g_unichar_iscntrl(c)) {
            space = out->len > 0;
            continue;
        }
        if (space) {
            if (length + 1 >= HOME_TILE_NAME_LIMIT) break;
            g_string_append_c(out, ' ');
            length++;
            space = FALSE;
        }
        g_string_append_unichar(out, c);
        length++;
    }
    if (out->len) return g_string_free(out, FALSE);
    g_string_free(out, TRUE);
    return address_site(uri);
}

static char *tile_address(const char *text) {
    if (!text || strlen(text) > 2048 || !g_utf8_validate(text, -1, NULL)) return NULL;
    g_autofree char *web = address_web_only(text);
    if (!web || strlen(web) > 2048) return NULL;
    return g_steal_pointer(&web);
}

GPtrArray *home_tiles_read(GKeyFile *state) {
    GPtrArray *tiles = g_ptr_array_new_with_free_func(free_tile);
    g_autofree char *group = home_group(state, FALSE);
    if (!group) return tiles;
    gsize title_count = 0;
    g_auto(GStrv) items = g_key_file_get_string_list(state, group, "items", NULL, NULL);
    g_auto(GStrv) titles = g_key_file_get_string_list(state, group, "titles", &title_count, NULL);
    for (guint i = 0; items && items[i] && tiles->len < HOME_TILE_LIMIT; i++) {
        if (!address_is_web(items[i])) continue;
        char *uri = tile_address(items[i]);
        if (!uri) continue;
        HomeTile *tile = g_new0(HomeTile, 1);
        tile->uri = uri;
        tile->source = g_strdup(items[i]);
        tile->index = i;
        const char *name = i < title_count && !g_str_equal(titles[i], items[i]) ? titles[i] : NULL;
        tile->name = clean_name(name, tile->uri);
        g_ptr_array_add(tiles, tile);
    }
    return tiles;
}

static int find_tile(const GPtrArray *tiles, const char *source) {
    for (guint i = 0; i < tiles->len; i++) {
        HomeTile *tile = g_ptr_array_index(tiles, i);
        if (g_strcmp0(tile->source, source) == 0) return (int)i;
    }
    return -1;
}

/* Preserve unshown items and keep titles paired even on old profiles that
 * saved only URLs. A NULL URI removes one item, or swaps two if to is set. */
static void write_change(GKeyFile *state, int from, int to, const char *uri, const char *title) {
    g_autofree char *group = home_group(state, TRUE);
    gsize count = 0, n = 0;
    g_auto(GStrv) old = g_key_file_get_string_list(state, group, "items", &count, NULL);
    g_auto(GStrv) titles = g_key_file_get_string_list(state, group, "titles", &n, NULL);
    g_autofree const char **urls = g_new0(const char *, count + 1);
    g_autofree const char **labels = g_new0(const char *, count + 1);
    guint next = 0;
    for (int i = 0; i < (int)count; i++) {
        int index = (to >= 0 && i == from) ? to : (to >= 0 && i == to) ? from : i;
        if (i == from && to < 0) {
            if (!uri) continue;
            urls[next] = uri;
            labels[next++] = title;
        } else {
            urls[next] = old[index];
            labels[next++] = index < (int)n ? titles[index] : old[index];
        }
    }
    if (from < 0) {
        urls[next] = uri;
        labels[next++] = title;
    }
    g_key_file_set_string_list(state, group, "items", urls, next);
    g_key_file_set_string_list(state, group, "titles", labels, next);
    g_key_file_set_integer(state, group, "sort-mode", 0);
}

static gboolean invalid(GError **error, const char *message) {
    g_set_error_literal(error, G_MARKUP_ERROR, G_MARKUP_ERROR_INVALID_CONTENT, message);
    return FALSE;
}

gboolean home_tile_save(GKeyFile *state, const char *source, const char *typed,
                        const char *name, GError **error) {
    g_autofree char *uri = tile_address(typed);
    if (!uri) return invalid(error, "Enter a website address without a username or password.");
    g_autoptr(GPtrArray) tiles = home_tiles_read(state);
    int i = find_tile(tiles, source);
    if (source && i < 0) return invalid(error, "This bookmark has changed. Reopen the tile.");
    if (!source && tiles->len >= HOME_TILE_LIMIT) return invalid(error, "There is room for 12 tiles.");
    g_autofree char *group = home_group(state, FALSE);
    g_auto(GStrv) all = group ? g_key_file_get_string_list(state, group, "items", NULL, NULL) : NULL;
    for (int j = 0; all && all[j]; j++) {
        if (!address_is_web(all[j]) || g_strcmp0(source, all[j]) == 0) continue;
        g_autofree char *other = tile_address(all[j]);
        if (g_strcmp0(other, uri) == 0) return invalid(error, "This site is already in Home.");
    }
    g_autofree char *label = clean_name(name, uri);
    HomeTile *tile = i < 0 ? NULL : g_ptr_array_index(tiles, i);
    write_change(state, tile ? (int)tile->index : -1, -1, uri, label);
    return TRUE;
}

gboolean home_tile_move(GKeyFile *state, const char *source, int step) {
    if (step != 1 && step != -1) return FALSE;
    g_autoptr(GPtrArray) tiles = home_tiles_read(state);
    int i = find_tile(tiles, source);
    if (i < 0 || i + step < 0 || i + step >= (int)tiles->len) return FALSE;
    HomeTile *from = g_ptr_array_index(tiles, i);
    HomeTile *to = g_ptr_array_index(tiles, i + step);
    write_change(state, from->index, to->index, NULL, NULL);
    return TRUE;
}

gboolean home_tile_remove(GKeyFile *state, const char *source) {
    g_autoptr(GPtrArray) tiles = home_tiles_read(state);
    int i = find_tile(tiles, source);
    if (i < 0) return FALSE;
    HomeTile *tile = g_ptr_array_index(tiles, i);
    write_change(state, tile->index, -1, NULL, NULL);
    return TRUE;
}
