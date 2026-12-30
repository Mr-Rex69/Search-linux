#pragma once

#include <libsoup/soup.h>

typedef struct SuggestRequest SuggestRequest;
typedef struct {
    SoupSession *session;
    SuggestRequest *pending;
} EngineSuggest;

typedef void (*SuggestResults)(const char *query, GStrv results, gpointer data);

gboolean suggest_sendable(const char *typed);
char *suggest_endpoint(const char *engine, const char *custom);
GStrv suggest_parse(const char *asked, const guint8 *data, gsize length);

void engine_suggest_start(EngineSuggest *client, const char *typed, const char *engine,
                          const char *custom, SuggestResults callback, gpointer data);
void engine_suggest_cancel(EngineSuggest *client);
void engine_suggest_clear(EngineSuggest *client);
