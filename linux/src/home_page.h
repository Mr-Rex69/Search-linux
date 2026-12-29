#pragma once

#include <gtk/gtk.h>
#include <webkit/webkit.h>

typedef struct {
    GtkWindow *parent;
    GtkWidget *root;
    GtkWidget *background;
    GtkWidget *content;
    GtkWidget *field;
    GtkWidget *tiles;
    GtkWidget *customize;
    GtkCssProvider *style;
    GKeyFile *state;
    char *image_path;
    gboolean private_tab;
    gboolean active;
    void (*navigate)(gpointer data, const char *url);
    void (*save)(gpointer data);
    gpointer data;
    WebKitFaviconDatabase *icons;
} HomePage;

void home_page_init(HomePage *home, GtkWindow *parent, GKeyFile *state, const char *data_dir,
                    void (*navigate)(gpointer, const char *), void (*save)(gpointer), gpointer data);
void home_page_present(HomePage *home, gboolean blank, gboolean private_tab,
                       WebKitFaviconDatabase *icons);
void home_page_apply(HomePage *home);
void home_page_clear(HomePage *home);
void home_settings_show(HomePage *home);
