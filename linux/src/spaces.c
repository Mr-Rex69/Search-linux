#include "spaces.h"

#include <string.h>

static void space_free(gpointer data) {
    Space *space = data;
    g_free(space->id);
    g_free(space->name);
    g_free(space->download_dir);
    g_free(space);
}

void spaces_free(Spaces *spaces) {
    if (!spaces) return;
    g_ptr_array_unref(spaces->items);
    g_free(spaces);
}

Space *spaces_find(const Spaces *spaces, const char *id) {
    for (guint i = 0; i < spaces->items->len; i++) {
        Space *space = g_ptr_array_index(spaces->items, i);
        if (g_strcmp0(id, space->id) == 0) return space;
    }
    return NULL;
}

static char *validated_name(const Spaces *spaces, const Space *existing,
                            const char *text, GError **error) {
    g_autofree char *name = g_strdup(text ? text : "");
    g_strstrip(name);
    if (!*name || !g_utf8_validate(name, -1, NULL) || g_utf8_strlen(name, -1) > 40 ||
        strpbrk(name, "\r\n\t")) {
        g_set_error_literal(error, G_FILE_ERROR, G_FILE_ERROR_INVAL,
                            "Use a name of 1 to 40 characters on one line.");
        return NULL;
    }
    g_autofree char *folded = g_utf8_casefold(name, -1);
    for (guint i = 0; i < spaces->items->len; i++) {
        Space *space = g_ptr_array_index(spaces->items, i);
        g_autofree char *other = g_utf8_casefold(space->name, -1);
        if (space != existing && g_str_equal(folded, other)) {
            g_set_error_literal(error, G_FILE_ERROR, G_FILE_ERROR_EXIST,
                                "That space name is already in use.");
            return NULL;
        }
    }
    return g_steal_pointer(&name);
}

Space *spaces_add(Spaces *spaces, const char *name, gboolean shared, GError **error) {
    char *clean = validated_name(spaces, NULL, name, error);
    if (!clean) return NULL;
    Space *space = g_new0(Space, 1);
    space->name = clean;
    space->id = g_uuid_string_random();
    space->shared = shared;
    g_ptr_array_add(spaces->items, space);
    return space;
}

gboolean spaces_edit(Spaces *spaces, Space *space, const char *name,
                     const char *download_dir, GError **error) {
    g_autofree char *clean = validated_name(spaces, space, name, error);
    if (!clean) return FALSE;
    g_autofree char *dir = g_strdup(download_dir ? download_dir : "");
    g_strstrip(dir);
    if (*dir && (!g_path_is_absolute(dir) || !g_file_test(dir, G_FILE_TEST_IS_DIR))) {
        g_set_error_literal(error, G_FILE_ERROR, G_FILE_ERROR_INVAL,
                            "Enter an existing folder's full path or leave it blank.");
        return FALSE;
    }
    g_free(space->name);
    space->name = g_steal_pointer(&clean);
    g_free(space->download_dir);
    space->download_dir = *dir ? g_steal_pointer(&dir) : NULL;
    return TRUE;
}

gboolean spaces_move(Spaces *spaces, Space *space, int step) {
    guint index;
    if ((step != -1 && step != 1) || !g_ptr_array_find(spaces->items, space, &index)) return FALSE;
    int next = (int)index + step;
    if (next < 0 || next >= (int)spaces->items->len) return FALSE;
    spaces->items->pdata[index] = spaces->items->pdata[next];
    spaces->items->pdata[next] = space;
    return TRUE;
}

static void read_space(Spaces *spaces, GKeyFile *state, const char *id) {
    gboolean personal = g_str_equal(id, PERSONAL_SPACE_ID);
    /* Persisted identifiers are also directory names. Never accept a path. */
    if ((!personal && !g_uuid_string_is_valid(id)) || spaces_find(spaces, id)) return;
    g_autofree char *key = g_strconcat("space-", id, NULL);
    g_autofree char *name = g_key_file_get_string(state, key, "name", NULL);
    Space *space = g_new0(Space, 1);
    space->id = g_strdup(id);
    space->name = validated_name(spaces, NULL, name, NULL);
    if (!space->name) space->name = personal ? g_strdup("Personal") :
        g_strdup_printf("Space %.8s", id);
    space->color = MAX(0, g_key_file_get_integer(state, key, "color", NULL));
    space->shared = personal || g_key_file_get_boolean(state, key, "shared", NULL);
    space->download_dir = g_key_file_get_string(state, key, "downloads", NULL);
    if (space->download_dir && !g_path_is_absolute(space->download_dir))
        g_clear_pointer(&space->download_dir, g_free);
    g_ptr_array_add(spaces->items, space);
}

Space *spaces_home(const Spaces *spaces) {
    for (guint i = 0; i < spaces->items->len; i++) {
        Space *space = g_ptr_array_index(spaces->items, i);
        if (space->home) return space;
    }
    return NULL;
}

Space *spaces_after_removal(const Spaces *spaces, const Space *victim) {
    if (!victim || spaces->items->len < 2 || !g_ptr_array_find(spaces->items, victim, NULL)) return NULL;
    if (!victim->home) return spaces_home(spaces);
    return g_ptr_array_index(spaces->items, g_ptr_array_index(spaces->items, 0) == victim ? 1 : 0);
}

gboolean spaces_remove(Spaces *spaces, Space *space, GKeyFile *state) {
    Space *fallback = spaces_after_removal(spaces, space);
    if (!fallback) return FALSE;
    if (spaces->active == space) spaces->active = fallback;
    if (space->home) fallback->home = TRUE;
    space_routes_forget(state, space->id);
    g_autofree char *group = g_strconcat("space-", space->id, NULL);
    g_key_file_remove_group(state, group, NULL);
    if (!space->shared) g_key_file_set_boolean(state, "space-cleanup", space->id, TRUE);
    g_ptr_array_remove(spaces->items, space);
    spaces_write(spaces, state);
    return TRUE;
}

Spaces *spaces_read(GKeyFile *state) {
    Spaces *spaces = g_new0(Spaces, 1);
    spaces->items = g_ptr_array_new_with_free_func(space_free);
    g_auto(GStrv) ids = g_key_file_get_string_list(state, "spaces", "order", NULL, NULL);
    for (guint i = 0; ids && ids[i]; i++) read_space(spaces, state, ids[i]);
    /* Profiles made before a home was recorded use Personal. A promoted
     * space retains its own storage regardless of its position in the list. */
    g_autofree char *home_id = g_key_file_get_string(state, "spaces", "home", NULL);
    Space *home = spaces_find(spaces, home_id);
    if (!home) {
        read_space(spaces, state, PERSONAL_SPACE_ID);
        home = spaces_find(spaces, PERSONAL_SPACE_ID);
    }
    home->home = TRUE;
    g_autofree char *active = g_key_file_get_string(state, "spaces", "active", NULL);
    spaces->active = spaces_find(spaces, active);
    if (!spaces->active) spaces->active = home;
    return spaces;
}

void spaces_write(const Spaces *spaces, GKeyFile *state) {
    g_autofree const char **order = g_new0(const char *, spaces->items->len);
    for (guint i = 0; i < spaces->items->len; i++) {
        Space *space = g_ptr_array_index(spaces->items, i);
        order[i] = space->id;
        g_autofree char *key = g_strconcat("space-", space->id, NULL);
        g_key_file_set_string(state, key, "name", space->name);
        g_key_file_set_boolean(state, key, "shared", space->shared);
        g_key_file_set_integer(state, key, "color", space->color);
        if (space->download_dir) g_key_file_set_string(state, key, "downloads", space->download_dir);
        else g_key_file_remove_key(state, key, "downloads", NULL);
    }
    g_key_file_set_string_list(state, "spaces", "order", order, spaces->items->len);
    g_key_file_set_string(state, "spaces", "active", spaces->active->id);
    g_key_file_set_string(state, "spaces", "home", spaces_home(spaces)->id);
}

static char *route_host(const char *address) {
    g_autoptr(GUri) uri = g_uri_parse(address, G_URI_FLAGS_ENCODED, NULL);
    if (!uri || g_uri_get_userinfo(uri) || !g_uri_get_host(uri)) return NULL;
    const char *scheme = g_uri_get_scheme(uri);
    if (g_strcmp0(scheme, "https") && g_strcmp0(scheme, "http")) return NULL;
    g_autofree char *ascii = g_hostname_to_ascii(g_uri_get_host(uri));
    if (!ascii || !*ascii) return NULL;
    g_autofree char *lower = g_ascii_strdown(ascii, -1);
    if (g_str_has_suffix(lower, ".")) lower[strlen(lower) - 1] = '\0';
    const char *host = lower;
    if (g_str_has_prefix(host, "www.") && strchr(host + 4, '.')) host += 4;
    if (g_hostname_is_ip_address(host) || g_str_equal(host, "localhost")) return g_strdup(host);
    if (!strchr(host, '.') || strlen(host) > 253) return NULL;
    g_auto(GStrv) labels = g_strsplit(host, ".", -1);
    for (guint i = 0; labels[i]; i++) {
        gsize len = strlen(labels[i]);
        if (!len || len > 63 || labels[i][0] == '-' || labels[i][len - 1] == '-') return NULL;
        for (const char *p = labels[i]; *p; p++) {
            if (!g_ascii_isalnum(*p) && *p != '-') return NULL;
        }
    }
    return g_strdup(host);
}

char *space_route_site(const char *input) {
    if (!input || !g_utf8_validate(input, -1, NULL)) return NULL;
    g_autofree char *trimmed = g_strdup(input);
    const char *name = g_strstrip(trimmed);
    if (g_str_has_prefix(name, "*.")) name += 2;
    if (!*name || strpbrk(name, "\\\r\n\t ")) return NULL;
    g_autofree char *url = strstr(name, "://") ? g_strdup(name) : g_strconcat("https://", name, NULL);
    return route_host(url);
}

gboolean space_route_set(GKeyFile *state, const char *site, const Space *target) {
    g_autofree char *host = space_route_site(site);
    if (!host || !target) return FALSE;
    g_key_file_set_string(state, "space-routes", host, target->id);
    return TRUE;
}

Space *space_route_target(const Spaces *spaces, GKeyFile *state, const char *url, gboolean external) {
    if (!url || spaces->items->len < 2 ||
        !g_key_file_get_boolean(state, "settings", "route-links", NULL)) return NULL;
    g_autofree char *host = route_host(url);
    if (!host) return NULL;
    /* Walk label boundaries from most to least specific. Never match a
     * suffix of an IP address, or turn a stale rule into a parent match. */
    gboolean ip = g_hostname_is_ip_address(host);
    for (const char *part = host; part; ) {
        g_autofree char *id = g_key_file_get_string(state, "space-routes", part, NULL);
        if (id) {
            Space *target = spaces_find(spaces, id);
            if (target) return target;
            break;
        }
        const char *dot = strchr(part, '.');
        if (ip || !dot || !strchr(dot + 1, '.')) break;
        part = dot + 1;
    }
    if (!external) return NULL;
    g_autofree char *fallback = g_key_file_get_string(state, "settings", "external-space", NULL);
    return spaces_find(spaces, fallback);
}

void space_routes_forget(GKeyFile *state, const char *space_id) {
    g_auto(GStrv) sites = g_key_file_get_keys(state, "space-routes", NULL, NULL);
    for (int i = 0; sites && sites[i]; i++) {
        g_autofree char *id = g_key_file_get_string(state, "space-routes", sites[i], NULL);
        if (!g_strcmp0(id, space_id)) g_key_file_remove_key(state, "space-routes", sites[i], NULL);
    }
    g_autofree char *fallback = g_key_file_get_string(state, "settings", "external-space", NULL);
    if (!g_strcmp0(fallback, space_id)) g_key_file_remove_key(state, "settings", "external-space", NULL);
}
