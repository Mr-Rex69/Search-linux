#pragma once

#include <webkit/webkit.h>

typedef struct {
    gint64 last_active;
    gint64 last_heard;
    gboolean checking;
    WebKitWebViewSessionState *snapshot;
    int scroll_x, scroll_y;
    gboolean restore_scroll;
} TabSleep;

typedef void (*SleepResult)(WebKitWebView *view, gboolean safe, int x, int y, gpointer data);

/* Times use the monotonic GLib clock. Snapshots never leave memory. */
gboolean tab_sleep_due(const TabSleep *sleep, gint64 now, guint pace);
void tab_sleep_watch(WebKitWebView *view);
void tab_sleep_loaded(WebKitWebView *view, TabSleep *sleep, WebKitLoadEvent event);
gboolean tab_sleep_busy(WebKitWebView *view);
void tab_sleep_check(WebKitWebView *view, SleepResult result, gpointer data);
gboolean tab_sleep_restore(WebKitWebView *view, TabSleep *sleep);
void tab_sleep_clear(TabSleep *sleep);
