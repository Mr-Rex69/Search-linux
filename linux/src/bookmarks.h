#pragma once
#include <glib.h>

typedef struct {
    char *name;
    GPtrArray *urls;
} BookmarkFolder;

BookmarkFolder *bookmark_folder_new(const char *name);
void bookmark_folder_free(gpointer data);
char *bookmark_html_export(GPtrArray *folders);
GPtrArray *bookmark_html_import(const char *html, GError **error);

/* Folder rename preserves its bookmarks; deletion moves bookmarks to the default folder. */
gboolean bookmark_folder_rename(GKeyFile *state, const char *old_name,
                                const char *new_name, GError **error);
gboolean bookmark_folder_delete(GKeyFile *state, const char *name, GError **error);
