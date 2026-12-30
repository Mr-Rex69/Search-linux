#include "engine_suggest.h"
#include "address.h"

#include <json-glib/json-glib.h>
#include <string.h>

#define MAX_RESPONSE (64 * 1024)
#define MAX_RESULTS 6

static gboolean sensitive(const char *token) {
    gboolean letters = FALSE, digits = FALSE, number = TRUE, encoded = TRUE;
    guint length = 0;
    for (const char *p = token; *p; p = g_utf8_next_char(p)) {
        gunichar c = g_utf8_get_char(p);
        if (g_unichar_isalpha(c)) letters = TRUE;
        if (g_unichar_isdigit(c)) digits = TRUE;
        else if (c != '-') number = FALSE;
        if (c > 127 || (!g_ascii_isalnum((char)c) && !strchr("+/=_-", (char)c))) encoded = FALSE;
        length++;
    }
    return (length >= 12 && letters && digits) || (length >= 9 && digits && number) ||
        (length >= 24 && encoded);
}

gboolean suggest_sendable(const char *typed) {
    if (!typed || !g_utf8_validate(typed, -1, NULL) || g_utf8_strlen(typed, -1) > 80) return FALSE;
    g_autofree char *text = g_strdup(typed);
    g_strstrip(text);
    if (!*text || *text == '~' || strpbrk(text, "/\\@\r\n\t") || g_uri_peek_scheme(text))
        return FALSE;
    for (const char *p = text; *p; p = g_utf8_next_char(p)) {
        gunichar c = g_utf8_get_char(p);
        if (g_unichar_iscntrl(c) || c == 0x2028 || c == 0x2029) return FALSE;
    }
    g_auto(GStrv) tokens = g_strsplit(text, " ", -1);
    if (!tokens[1] && strchr(text, '.')) return FALSE;
    for (int i = 0; tokens[i]; i++) {
        if (!*tokens[i]) continue;
        if (sensitive(tokens[i]) || g_uri_peek_scheme(tokens[i])) return FALSE;
        g_autofree char *url = address_web_only(tokens[i]);
        if (url) return FALSE;
    }
    return TRUE;
}

char *suggest_endpoint(const char *engine, const char *custom) {
    const struct { const char *engine, *url; } providers[] = {
        {"DuckDuckGo", "https://duckduckgo.com/ac/?q=%s&type=list"},
        {"Google", "https://suggestqueries.google.com/complete/search?client=firefox&q=%s"},
        {"Bing", "https://www.bing.com/osjson.aspx?query=%s"},
        {"Ecosia", "https://ac.ecosia.org/autocomplete?q=%s&type=list"},
        {"Startpage", "https://www.startpage.com/osuggestions?q=%s"},
        {"Kagi", "https://kagi.com/api/autosuggest?q=%s"},
        {"Brave", "https://search.brave.com/api/suggest?q=%s"},
        {"Qwant", "https://api.qwant.com/api/suggest/?q=%s&client=opensearch"}
    };
    for (guint i = 0; i < G_N_ELEMENTS(providers); i++)
        if (g_strcmp0(engine, providers[i].engine) == 0) return g_strdup(providers[i].url);
    return g_strcmp0(engine, "Custom") == 0 ? address_template(custom, TRUE) : NULL;
}

GStrv suggest_parse(const char *asked, const guint8 *data, gsize length) {
    if (!data || !length || length > MAX_RESPONSE || !g_utf8_validate((const char *)data, length, NULL))
        return NULL;
    g_autoptr(JsonParser) parser = json_parser_new();
    if (!json_parser_load_from_data(parser, (const char *)data, length, NULL)) return NULL;
    JsonNode *root = json_parser_get_root(parser);
    if (!root || !JSON_NODE_HOLDS_ARRAY(root)) return NULL;
    JsonArray *top = json_node_get_array(root);
    if (json_array_get_length(top) < 2) return NULL;
    JsonNode *second = json_array_get_element(top, 1);
    if (!JSON_NODE_HOLDS_ARRAY(second)) return NULL;
    JsonArray *words = json_node_get_array(second);
    g_autoptr(GHashTable) seen = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
    g_autofree char *input = g_utf8_casefold(asked, -1);
    g_hash_table_add(seen, g_strdup(g_strstrip(input)));
    GPtrArray *result = g_ptr_array_new_with_free_func(g_free);
    for (guint i = 0; i < json_array_get_length(words) && result->len < MAX_RESULTS; i++) {
        JsonNode *value = json_array_get_element(words, i);
        if (!JSON_NODE_HOLDS_VALUE(value) || json_node_get_value_type(value) != G_TYPE_STRING) continue;
        g_autofree char *word = g_strdup(json_node_get_string(value));
        if (!word || !*g_strstrip(word) || g_utf8_strlen(word, -1) > 200) continue;
        gboolean valid = TRUE;
        for (const char *p = word; *p; p = g_utf8_next_char(p)) {
            gunichar c = g_utf8_get_char(p);
            if (g_unichar_iscntrl(c) || (c >= 0x2028 && c <= 0x202e) ||
                (c >= 0x2066 && c <= 0x2069)) valid = FALSE;
        }
        if (valid && g_hash_table_add(seen, g_utf8_casefold(word, -1)))
            g_ptr_array_add(result, g_steal_pointer(&word));
    }
    g_ptr_array_add(result, NULL);
    return (GStrv)g_ptr_array_free(result, FALSE);
}

/* The client owns a single pending query. A cancelled in-flight request
 * retains only its own data until libsoup returns, never the browser. */
struct SuggestRequest {
    EngineSuggest *owner;
    char *query;
    char *endpoint;
    SuggestResults callback;
    gpointer data;
    guint delay;
    guint timeout;
    SoupMessage *message;
    GCancellable *cancel;
    GInputStream *stream;
    GByteArray *body;
};

static void request_done(SuggestRequest *request, gboolean success) {
    g_clear_handle_id(&request->delay, g_source_remove);
    g_clear_handle_id(&request->timeout, g_source_remove);
    if (request->owner) {
        request->owner->pending = NULL;
        if (success && !g_cancellable_is_cancelled(request->cancel)) {
            g_auto(GStrv) words = suggest_parse(request->query, request->body->data, request->body->len);
            if (words && words[0]) request->callback(request->query, words, request->data);
        }
    }
    g_clear_object(&request->stream);
    g_clear_object(&request->message);
    g_clear_object(&request->cancel);
    g_byte_array_unref(request->body);
    g_free(request->query);
    g_free(request->endpoint);
    g_free(request);
}

void engine_suggest_cancel(EngineSuggest *client) {
    SuggestRequest *request = client->pending;
    if (!request) return;
    client->pending = NULL;
    request->owner = NULL;
    request->data = NULL;
    if (request->delay) request_done(request, FALSE);
    else g_cancellable_cancel(request->cancel);
}

void engine_suggest_clear(EngineSuggest *client) {
    engine_suggest_cancel(client);
    g_clear_object(&client->session);
}

static gboolean timed_out(gpointer data) {
    SuggestRequest *request = data;
    request->timeout = 0;
    g_cancellable_cancel(request->cancel);
    return G_SOURCE_REMOVE;
}

static void read_chunk(GObject *object, GAsyncResult *result, gpointer data) {
    SuggestRequest *request = data;
    g_autoptr(GBytes) bytes = g_input_stream_read_bytes_finish(G_INPUT_STREAM(object), result, NULL);
    if (!bytes || !request->owner || request->body->len + g_bytes_get_size(bytes) > MAX_RESPONSE) {
        request_done(request, FALSE);
        return;
    }
    gsize count;
    const guint8 *chunk = g_bytes_get_data(bytes, &count);
    if (!count) {
        request_done(request, TRUE);
        return;
    }
    g_byte_array_append(request->body, chunk, count);
    g_input_stream_read_bytes_async(request->stream, 4096, G_PRIORITY_LOW, request->cancel,
                                    read_chunk, request);
}

static void response_received(GObject *object, GAsyncResult *result, gpointer data) {
    SuggestRequest *request = data;
    request->stream = soup_session_send_finish(SOUP_SESSION(object), result, NULL);
    if (!request->owner || !request->stream || soup_message_get_status(request->message) != SOUP_STATUS_OK) {
        request_done(request, FALSE);
        return;
    }
    g_input_stream_read_bytes_async(request->stream, 4096, G_PRIORITY_LOW, request->cancel,
                                    read_chunk, request);
}

static gboolean send_query(gpointer data) {
    SuggestRequest *request = data;
    request->delay = 0;
    g_autofree char *url = address_expand(request->endpoint, request->query);
    request->message = url ? soup_message_new("GET", url) : NULL;
    if (!request->message) {
        request_done(request, FALSE);
        return G_SOURCE_REMOVE;
    }
    soup_message_add_flags(request->message,
        SOUP_MESSAGE_NO_REDIRECT | SOUP_MESSAGE_DO_NOT_USE_AUTH_CACHE);
    soup_message_disable_feature(request->message, SOUP_TYPE_COOKIE_JAR);
    soup_message_headers_replace(soup_message_get_request_headers(request->message),
                                 "Accept", "application/json, application/x-suggestions+json");
    EngineSuggest *client = request->owner;
    if (!client->session) client->session = soup_session_new();
    request->timeout = g_timeout_add(800, timed_out, request);
    soup_session_send_async(client->session, request->message, G_PRIORITY_LOW, request->cancel,
                             response_received, request);
    return G_SOURCE_REMOVE;
}

void engine_suggest_start(EngineSuggest *client, const char *typed, const char *engine,
                          const char *custom, SuggestResults callback, gpointer data) {
    engine_suggest_cancel(client);
    if (!suggest_sendable(typed)) return;
    char *endpoint = suggest_endpoint(engine, custom);
    if (!endpoint) return;
    SuggestRequest *request = g_new0(SuggestRequest, 1);
    request->owner = client;
    request->query = g_strdup(typed);
    request->endpoint = endpoint;
    request->callback = callback;
    request->data = data;
    request->body = g_byte_array_new();
    request->cancel = g_cancellable_new();
    request->delay = g_timeout_add(120, send_query, request);
    client->pending = request;
}
