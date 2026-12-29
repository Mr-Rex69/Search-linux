#pragma once

#include <glib.h>

#define PERSONAL_SPACE_ID "personal"

typedef struct {
    char *id;
    char *name;
    char *download_dir;
    gboolean shared;
    guint color;
} Space;

typedef struct {
    GPtrArray *items;
    Space *active;
} Spaces;

Spaces *spaces_read(GKeyFile *state);
void spaces_write(const Spaces *spaces, GKeyFile *state);
void spaces_free(Spaces *spaces);
G_DEFINE_AUTOPTR_CLEANUP_FUNC(Spaces, spaces_free)
Space *spaces_find(const Spaces *spaces, const char *id);
Space *spaces_add(Spaces *spaces, const char *name, gboolean shared, GError **error);
gboolean spaces_edit(Spaces *spaces, Space *space, const char *name,
                     const char *download_dir, GError **error);
gboolean spaces_move(Spaces *spaces, Space *space, int step);
