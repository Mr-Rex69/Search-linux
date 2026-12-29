#pragma once
#include <glib.h>

typedef struct {
    char *name;
    GPtrArray *urls;
    GPtrArray *titles; /* Parallel to urls; falls back to URL when absent. */
} BookmarkFolder;

char *bookmark_group_name(const char *name);
BookmarkFolder *bookmark_folder_new(const char *name);
void bookmark_folder_free(gpointer data);
char *bookmark_html_export(GPtrArray *folders);
GPtrArray *bookmark_html_import(const char *html, GError **error);

/* Folder rename preserves its bookmarks; deletion moves bookmarks to the default folder. */
gboolean bookmark_folder_rename(GKeyFile *state, const char *old_name,
                                const char *new_name, GError **error);
gboolean bookmark_folder_delete(GKeyFile *state, const char *name, GError **error);

/* Edit a bookmark URL in place or move it between named folders. */
gboolean bookmark_entry_update(GKeyFile *state, const char *folder,
                               const char *old_url, const char *new_url,
                               GError **error);
gboolean bookmark_entry_move(GKeyFile *state, const char *source_folder,
                             const char *destination_folder, const char *url,
                             GError **error);

/* Sort a folder while keeping each saved title paired with its URL.
 * mode: 0 title ascending, 1 title descending, 2 URL ascending, 3 URL descending. */
gboolean bookmark_folder_sort(GKeyFile *state, const char *folder, guint mode,
                              GError **error);

/* Move a bookmark one position up (-1) or down (+1), preserving its title. */
gboolean bookmark_entry_reorder(GKeyFile *state, const char *folder,
                                const char *url, gint offset, GError **error);

/* Store a display title alongside an existing bookmark URL. */
gboolean bookmark_entry_set_title(GKeyFile *state, const char *folder,
                                  const char *url, const char *title,
                                  GError **error);
