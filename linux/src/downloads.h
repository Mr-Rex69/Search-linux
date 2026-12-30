#pragma once

#include <webkit/webkit.h>

typedef struct DownloadItem DownloadItem;
typedef struct DownloadRow DownloadRow;
typedef struct {
    GPtrArray *items;
    GKeyFile *state;
    GtkWidget *window, *search, *list, *empty, *clear, *summary;
    char *query;
    char *space;
    int private_tab;
    guint serial;
    void (*changed)(gpointer data, const char *message);
    gboolean (*retry)(gpointer data, DownloadItem *item);
    gpointer data;
} Downloads;

struct DownloadItem {
    Downloads *owner;
    WebKitDownload *download;
    DownloadRow *row;
    guint id;
    char *group, *space, *directory, *filename, *path, *url, *error;
    gint64 started;
    gint64 updated;
    guint64 bytes;
    int private_tab;
    gboolean failed, finished, forgotten;
};

void downloads_init(Downloads *downloads, GKeyFile *state, void (*changed)(gpointer, const char *),
                    gboolean (*retry)(gpointer, DownloadItem *), gpointer data);
void downloads_scope(Downloads *downloads, int private_tab, const char *space);
gboolean downloads_forget_space(Downloads *downloads, const char *space);
void downloads_forget_private(Downloads *downloads, int tab_id);
void downloads_open(Downloads *downloads, GtkWindow *parent);
void downloads_close(Downloads *downloads);
void downloads_free(Downloads *downloads);
void downloads_start(Downloads *downloads, WebKitDownload *download, const char *directory,
                     const char *space, int private_tab);
gboolean downloads_busy(Downloads *downloads, WebKitWebView *view);
DownloadItem *downloads_lookup(Downloads *downloads, WebKitDownload *download);
char *download_unique_path(Downloads *downloads, const char *directory, const char *name);
gboolean download_matches(DownloadItem *item, const char *folded_query);
void downloads_clear_finished(Downloads *downloads);
