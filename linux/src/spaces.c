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

Spaces *spaces_read(GKeyFile *state) {
    Spaces *spaces = g_new0(Spaces, 1);
    spaces->items = g_ptr_array_new_with_free_func(space_free);
    g_auto(GStrv) ids = g_key_file_get_string_list(state, "spaces", "order", NULL, NULL);
    for (guint i = 0; ids && ids[i]; i++) read_space(spaces, state, ids[i]);
    if (!spaces_find(spaces, PERSONAL_SPACE_ID)) read_space(spaces, state, PERSONAL_SPACE_ID);
    g_autofree char *active = g_key_file_get_string(state, "spaces", "active", NULL);
    spaces->active = spaces_find(spaces, active);
    if (!spaces->active) spaces->active = spaces_find(spaces, PERSONAL_SPACE_ID);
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
}
