#pragma once
#include <glib.h>

#define HOME_TILE_LIMIT 12
#define HOME_TILE_NAME_LIMIT 60

typedef struct {
    char *name;
    char *uri;
    char *source;
    guint index;
} HomeTile;

/* Tiles are a filtered view of the Home bookmark folder. Use the source URL
 * as the identity so editing never touches a hidden file or bookmarklet. */
GPtrArray *home_tiles_read(GKeyFile *state);
gboolean home_tile_save(GKeyFile *state, const char *source, const char *typed,
                        const char *name, GError **error);
gboolean home_tile_move(GKeyFile *state, const char *source, int step);
gboolean home_tile_remove(GKeyFile *state, const char *source);
