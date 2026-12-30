#pragma once

#include <glib.h>

/* Only a committed user action can open a local file. An unsupported explicit
 * scheme or missing file returns NULL instead of becoming a remote search. */
char *address_resolve(const char *input, const char *engine, gboolean allow_files);
char *address_engine(GKeyFile *settings);
char *address_search(const char *query, const char *engine);
char *address_template(const char *input, gboolean require_https);
char *address_expand(const char *pattern, const char *query);
/* A web address only. Never turns non-address input into a search. */
char *address_web_only(const char *input);
char *address_site(const char *uri);
gboolean address_is_web(const char *uri);
