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
