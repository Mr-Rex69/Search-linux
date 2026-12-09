#ifndef SEARCH_LINUX_PASSWORDS_H
#define SEARCH_LINUX_PASSWORDS_H

#include <webkit/webkit.h>

char *passwords_generate(gsize length, GError **error);

void passwords_show(GtkWindow *parent, const char *initial_uri, WebKitWebView *view, const char *profile_name);
gboolean passwords_delete_profile(const char *profile_name, GError **error);
gboolean passwords_rename_profile(const char *old_name, const char *new_name, GError **error);

#endif
