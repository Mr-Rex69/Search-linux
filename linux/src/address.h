#pragma once

#include <glib.h>

/* Only a committed user action can open a local file. An unsupported explicit
 * scheme or missing file returns NULL instead of becoming a remote search. */
char *address_resolve(const char *input, const char *engine, gboolean allow_files);
char *address_search(const char *query, const char *engine);
char *address_site(const char *uri);
gboolean address_is_web(const char *uri);
