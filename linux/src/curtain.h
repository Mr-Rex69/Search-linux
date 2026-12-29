#pragma once

#include <webkit/webkit.h>

#define CURTAIN_WORLD "org.searchlinux.ElementPicker"

typedef enum { CURTAIN_ADD, CURTAIN_RESTORE, CURTAIN_PICK, CURTAIN_CANCEL } CurtainAction;
typedef void (*CurtainResult)(WebKitWebView *view, const char *group, CurtainAction action,
                              const char *selector);

void curtain_apply(WebKitWebView *view, GKeyFile *state, const char *group, const char *uri);
void curtain_pick(WebKitWebView *view, const char *group, CurtainResult report);
gboolean curtain_cancel(WebKitWebView *view);
void curtain_manage(WebKitWebView *view, GtkWindow *parent, GKeyFile *state,
                    const char *group, CurtainResult report);
