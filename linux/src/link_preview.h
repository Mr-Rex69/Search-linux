#pragma once

#include <webkit/webkit.h>

typedef struct {
    GtkWidget *overlay, *panel, *site, *title, *back, *forward, *keep, *close;
    GtkStack *stack;
    void (*action)(gpointer user_data, gboolean keep);
    gpointer user_data;
} LinkPreview;

void link_preview_init(LinkPreview *preview, GtkOverlay *canvas,
                       void (*action)(gpointer, gboolean), gpointer user_data);
WebKitWebView *link_preview_view(LinkPreview *preview);
void link_preview_present(LinkPreview *preview, WebKitWebView *view);
void link_preview_update(LinkPreview *preview, WebKitWebView *view);
