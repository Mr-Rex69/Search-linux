#pragma once

#include <glib.h>

#define PERSONAL_SPACE_ID "personal"

typedef struct {
    char *id;
    char *name;
    char *download_dir;
    gboolean shared;
    gboolean home;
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
Space *spaces_home(const Spaces *spaces);
Space *spaces_after_removal(const Spaces *spaces, const Space *victim);
gboolean spaces_remove(Spaces *spaces, Space *space, GKeyFile *state);
Space *spaces_add(Spaces *spaces, const char *name, gboolean shared, GError **error);
gboolean spaces_edit(Spaces *spaces, Space *space, const char *name,
                     const char *download_dir, GError **error);
gboolean spaces_move(Spaces *spaces, Space *space, int step);

/* Host rules are consulted only for new-tab web links or desktop launches. */
char *space_route_site(const char *input);
gboolean space_route_set(GKeyFile *state, const char *site, const Space *target);
Space *space_route_target(const Spaces *spaces, GKeyFile *state, const char *url, gboolean external);
void space_routes_forget(GKeyFile *state, const char *space_id);
