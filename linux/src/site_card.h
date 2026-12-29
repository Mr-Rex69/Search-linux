#pragma once

#include <webkit/webkit.h>

typedef enum {
    SITE_OPEN, SITE_COPY, SITE_PRINT, SITE_ZOOM_IN, SITE_ZOOM_OUT, SITE_ZOOM_RESET,
    SITE_BLOCK, SITE_AUTOPLAY, SITE_AWAKE, SITE_RELOAD, SITE_HIDE
} SiteCommand;

typedef struct {
    GtkWidget *button;
    GtkWidget *popover;
    GtkWidget *title;
    GtkWidget *entry;
    GtkWidget *connection;
    GtkWidget *scope;
    GtkWidget *zoom;
    GtkWidget *block;
    GtkWidget *autoplay;
    GtkWidget *awake;
    GtkWidget *actions;
    gboolean filling;
    int tab_id;
    gpointer data;
    void (*prepare)(gpointer data);
    void (*command)(gpointer data, SiteCommand action);
} SiteCard;

void site_card_init(SiteCard *card, void (*prepare)(gpointer),
                    void (*command)(gpointer, SiteCommand), gpointer data);
void site_card_update(SiteCard *card, WebKitWebView *view, int tab_id,
                      const char *uri, const char *scope, gboolean blocked,
                      gboolean autoplay, gboolean awake);
void site_card_zoom(SiteCard *card, double level);
