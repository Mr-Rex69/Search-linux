/* Inspect the pending request in this test binary so the HTTP fixture can
 * replace its destination. The shipped client only permits HTTPS. */
#include "../src/engine_suggest.c"
#include "suggestions.h"

static void templates(void) {
    g_autofree char *pattern = address_template("  search.example/find/%s?q=%s  ", TRUE);
    g_assert_cmpstr(pattern, ==, "https://search.example/find/%s?q=%s");
    g_autofree char *url = address_search("ß +&/=", pattern);
    g_assert_cmpstr(url, ==,
        "https://search.example/find/%C3%9F%20%2B%26%2F%3D?q=%C3%9F%20%2B%26%2F%3D");
    const char *bad[] = {"http://x.test/?q=%s", "javascript://x/%s", "file:///tmp/%s",
        "https://%s.com/", "https://a:%s/", "https://user@x.test/?q=%s", "x.test",
        "https:///q=%s", "https://word word/%s", "https://bad\\@example.com/%s", NULL};
    for (int i = 0; bad[i]; i++) g_assert_null(address_template(bad[i], TRUE));
    g_autoptr(GKeyFile) settings = g_key_file_new();
    g_key_file_set_string(settings, "settings", "search-engine", "Custom");
    g_autofree char *empty = address_engine(settings);
    g_assert_null(address_search("query", empty));
    g_key_file_set_string(settings, "settings", "custom-search", "http://localhost:8080/?q=%s");
    g_autofree char *custom = address_engine(settings);
    g_assert_cmpstr(custom, ==, "http://localhost:8080/?q=%s");
    g_assert_null(suggest_endpoint("Custom", custom));
    g_autofree char *qwant = address_search("query", "Qwant");
    g_autofree char *start = address_search("query", "Startpage");
    g_assert_cmpstr(qwant, ==, "https://www.qwant.com/?q=query");
    g_assert_cmpstr(start, ==, "https://www.startpage.com/sp/search?query=query");
}

static void sendable(void) {
    const char *bad[] = {"", "     ", "localhost", "127.0.0.1:8888", "printer.local",
        "http://example.org", "search example.org", "two@a.org", "mailto:user", "~/test",
        "c:\\folder", "words\nhere", "about:blank", "s3cr3t000000", "123-456-789",
        "abcdefghijklmnopqrstuvwxyz", "read me.txt", "credentials.json", "[::1]", NULL};
    for (int i = 0; bad[i]; i++) g_assert_false(suggest_sendable(bad[i]));
    g_assert_true(suggest_sendable("dark skies"));
    g_assert_true(suggest_sendable("京都 カフェ"));
    g_assert_true(suggest_sendable("linux 2026"));
    g_autofree char *long_text = g_strnfill(81, 'x');
    g_assert_false(suggest_sendable(long_text));
}

static void parse_response(void) {
    const char json[] = "[\"tea\",[null,4,{},\"TEA\", \"  \", \" drink \",\"Drink\","
        "\"invalid\\nrow\", \"\\u202efoo\", \"2\", \"3\", \"4\", \"5\", \"6\", \"7\"]]";
    g_auto(GStrv) words = suggest_parse(" tea ", (const guint8 *)json, strlen(json));
    g_assert_cmpuint(g_strv_length(words), ==, 6);
    g_assert_cmpstr(words[0], ==, "drink");
    g_assert_cmpstr(words[5], ==, "6");
    g_assert_null(suggest_parse("", (const guint8 *)json, MAX_RESPONSE + 1));
    g_assert_null(suggest_parse("", (const guint8 *)"[]", 2));
    g_assert_null(suggest_parse("", (const guint8 *)"[1,{}]", 6));
    g_assert_null(suggest_parse("", (const guint8 *)"bad", 3));
}

static void suggestions_are_searches(void) {
    g_autoptr(Suggestions) normal = suggestions_new("tea", FALSE, FALSE);
    g_autoptr(Suggestions) private = suggestions_new("tea", TRUE, FALSE);
    g_autoptr(Suggestions) tabs = suggestions_new("tea", FALSE, TRUE);
    suggestions_add_engine(normal, "https://example.org", "Google");
    suggestions_add_engine(normal, "https://example.org", "Google");
    suggestions_add_engine(private, "https://example.org", "Google");
    suggestions_add_engine(tabs, "https://example.org", "Google");
    g_assert_cmpuint(private->items->len, ==, 0);
    g_assert_cmpuint(tabs->items->len, ==, 0);
    g_assert_cmpuint(normal->items->len, ==, 1);
    SearchPick *pick = g_ptr_array_index(normal->items, 0);
    g_assert_cmpint(pick->source, ==, PICK_ENGINE);
    g_assert_cmpstr(pick->uri, ==, "https://www.google.com/search?q=https%3A%2F%2Fexample.org");
}

static void received(const char *query, GStrv words, gpointer data) {
    g_assert_cmpstr(query, ==, "tea leaves");
    g_assert_cmpstr(words[0], ==, "tea leaves green");
    (*(int *)data)++;
}

static void cancel_before_send(void) {
    EngineSuggest client = {0};
    int calls = 0;
    engine_suggest_start(&client, "tea", "Google", NULL, received, &calls);
    g_assert_nonnull(client.pending);
    engine_suggest_start(&client, "localhost", "Google", NULL, received, &calls);
    g_assert_null(client.pending);
    engine_suggest_start(&client, "tea leaves", "Custom", NULL, received, &calls);
    g_assert_null(client.pending);
    engine_suggest_start(&client, "tea leaves", "Custom", "https://x.test/%s", received, &calls);
    engine_suggest_clear(&client);
    g_assert_null(client.session);
    g_assert_null(client.pending);
    g_assert_cmpint(calls, ==, 0);
}

static void serve(SoupServer *server, SoupServerMessage *message, const char *path,
                  GHashTable *query, gpointer data) {
    (void)server;
    (*(int *)data)++;
    g_assert_cmpstr(g_hash_table_lookup(query, "q"), ==, "tea leaves");
    SoupMessageHeaders *headers = soup_server_message_get_request_headers(message);
    g_assert_null(soup_message_headers_get_one(headers, "Cookie"));
    g_assert_null(soup_message_headers_get_one(headers, "Referer"));
    g_assert_null(soup_message_headers_get_one(headers, "Authorization"));
    if (g_str_equal(path, "/redirect")) {
        soup_server_message_set_redirect(message, SOUP_STATUS_FOUND, "/result?q=tea%20leaves");
        return;
    }
    soup_message_headers_append(soup_server_message_get_response_headers(message),
                                "Set-Cookie", "fixture=hidden");
    soup_server_message_set_status(message, SOUP_STATUS_OK, NULL);
    const char *response = "[\"tea leaves\",[\"tea leaves green\"]]";
    soup_server_message_set_response(message, "application/json", SOUP_MEMORY_COPY,
                                     response, strlen(response));
}

static void loopback(void) {
    int requests = 0, calls = 0;
    g_autoptr(SoupServer) server = soup_server_new(NULL, NULL);
    soup_server_add_handler(server, NULL, serve, &requests, NULL);
    g_autoptr(GError) error = NULL;
    if (!soup_server_listen_local(server, 0, SOUP_SERVER_LISTEN_IPV4_ONLY, &error)) {
        if (g_error_matches(error, G_IO_ERROR, G_IO_ERROR_PERMISSION_DENIED)) {
            g_test_skip("No loopback sockets in this environment");
            return;
        }
        g_assert_no_error(error);
    }
    GSList *uris = soup_server_get_uris(server);
    g_autofree char *base = g_uri_to_string(uris->data);
    g_slist_free_full(uris, (GDestroyNotify)g_uri_unref);
    EngineSuggest client = {0};
    for (int i = 0; i < 2; i++) {
        engine_suggest_start(&client, "tea leaves", "Google", NULL, received, &calls);
        g_free(client.pending->endpoint);
        client.pending->endpoint = g_strconcat(base, i ? "redirect" : "result", "?q=%s", NULL);
        gint64 end = g_get_monotonic_time() + 3 * G_TIME_SPAN_SECOND;
        while (client.pending && g_get_monotonic_time() < end) {
            g_main_context_iteration(NULL, FALSE);
            g_usleep(1000);
        }
        g_assert_null(client.pending);
        g_assert_cmpint(calls, ==, 1);
    }
    g_assert_cmpint(requests, ==, 2);
    engine_suggest_clear(&client);
    soup_server_disconnect(server);
}

int main(int argc, char **argv) {
    g_test_init(&argc, &argv, NULL);
    g_test_add_func("/providers/templates", templates);
    g_test_add_func("/providers/sendable", sendable);
    g_test_add_func("/providers/parse", parse_response);
    g_test_add_func("/providers/rows", suggestions_are_searches);
    g_test_add_func("/providers/cancel", cancel_before_send);
    g_test_add_func("/providers/loopback", loopback);
    return g_test_run();
}
