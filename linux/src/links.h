#pragma once

#include <webkit/webkit.h>

typedef enum {
    LINK_DEFAULT, LINK_NEW_WINDOW, LINK_BACKGROUND, LINK_FOREGROUND, LINK_PRIVATE, LINK_SPLIT, LINK_SHIFT, LINK_PREVIEW
} LinkTarget;

typedef gboolean (*LinkOpen)(WebKitWebView *source, const char *url, LinkTarget target);

LinkTarget link_target(guint button, GdkModifierType modifiers);
gboolean link_behind(WebKitNavigationAction *action);
void links_attach(WebKitWebView *view, LinkOpen open);
