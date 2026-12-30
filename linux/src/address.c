#include "address.h"

#include <gio/gio.h>
#include <string.h>

char *address_expand(const char *pattern, const char *query) {
    if (!pattern || !query || !strstr(pattern, "%s")) return NULL;
    g_autofree char *encoded = g_uri_escape_string(query, NULL, FALSE);
    g_auto(GStrv) pieces = g_strsplit(pattern, "%s", -1);
    return g_strjoinv(encoded, pieces);
}

/* Templates may substitute in the path, query or fragment. Never let
 * user-entered words choose a scheme, credentials, host or port. */
char *address_template(const char *input, gboolean require_https) {
    g_autofree char *raw = g_strdup(input ? input : "");
    g_strstrip(raw);
    if (!*raw || strlen(raw) > 2048 || strpbrk(raw, " \\\r\n\t") || !strstr(raw, "%s")) return NULL;
    g_autofree char *pattern = strstr(raw, "://") ? g_strdup(raw) : g_strconcat("https://", raw, NULL);
    if (!address_is_web(pattern) || (require_https && g_ascii_strncasecmp(pattern, "https://", 8)))
        return NULL;
    const char *authority = strstr(pattern, "://") + 3;
    const char *end = strpbrk(authority, "/?#");
    if (!end || end == authority || strstr(pattern, "%s") < end) return NULL;
    g_autofree char *sample = address_expand(pattern, "sample");
    g_autoptr(GUri) parsed = g_uri_parse(sample, G_URI_FLAGS_ENCODED, NULL);
    if (!parsed || !g_uri_get_host(parsed) || !*g_uri_get_host(parsed) || g_uri_get_userinfo(parsed))
        return NULL;
    return g_steal_pointer(&pattern);
}

char *address_engine(GKeyFile *settings) {
    g_autofree char *engine = g_key_file_get_string(settings, "settings", "search-engine", NULL);
    if (!engine) return g_strdup("DuckDuckGo");
    if (g_str_equal(engine, "Custom")) {
        g_autofree char *url = g_key_file_get_string(settings, "settings", "custom-search", NULL);
        char *valid = address_template(url, FALSE);
        if (valid) return valid;
    }
    return g_steal_pointer(&engine);
}

char *address_search(const char *query, const char *engine) {
    /* A missing custom template should never silently send queries to another provider. */
    if (g_strcmp0(engine, "Custom") == 0) return NULL;
    if (engine && strstr(engine, "%s")) {
        g_autofree char *pattern = address_template(engine, FALSE);
        return pattern ? address_expand(pattern, query) : NULL;
    }
    const char *base = "https://duckduckgo.com/?q=";
    if (g_strcmp0(engine, "Google") == 0) base = "https://www.google.com/search?q=";
    else if (g_strcmp0(engine, "Brave") == 0) base = "https://search.brave.com/search?q=";
    else if (g_strcmp0(engine, "Bing") == 0) base = "https://www.bing.com/search?q=";
    else if (g_strcmp0(engine, "Ecosia") == 0) base = "https://www.ecosia.org/search?q=";
    else if (g_strcmp0(engine, "Kagi") == 0) base = "https://kagi.com/search?q=";
    else if (g_strcmp0(engine, "Qwant") == 0) base = "https://www.qwant.com/?q=";
    else if (g_strcmp0(engine, "Startpage") == 0) base = "https://www.startpage.com/sp/search?query=";
    g_autofree char *escaped = g_uri_escape_string(query, NULL, FALSE);
    return g_strconcat(base, escaped, NULL);
}

gboolean address_is_web(const char *uri) {
    return uri && (!g_ascii_strncasecmp(uri, "https://", 8) ||
                   !g_ascii_strncasecmp(uri, "http://", 7));
}

static gboolean local_host(const char *host) {
    const char *suffixes[] = {".localhost", ".local", ".lan", ".home",
                              ".home.arpa", ".localdomain", ".internal"};
    if (!g_ascii_strcasecmp(host, "localhost")) return TRUE;
    g_autofree char *lower = g_ascii_strdown(host, -1);
    for (guint i = 0; i < G_N_ELEMENTS(suffixes); i++)
        if (g_str_has_suffix(lower, suffixes[i])) return TRUE;
    g_autoptr(GInetAddress) ip = g_inet_address_new_from_string(host);
    if (!ip) return FALSE;
    if (g_inet_address_get_is_loopback(ip) || g_inet_address_get_is_any(ip)) return TRUE;
    if (g_inet_address_get_family(ip) != G_SOCKET_FAMILY_IPV4) return FALSE;
    const guint8 *bytes = g_inet_address_to_bytes(ip);
    return bytes[0] == 10 || (bytes[0] == 192 && bytes[1] == 168) ||
           (bytes[0] == 172 && bytes[1] >= 16 && bytes[1] <= 31);
}

static gboolean looks_like_host(const char *host) {
    if (g_hostname_is_ip_address(host) || !g_ascii_strcasecmp(host, "localhost")) return TRUE;
    if (!strchr(host, '.') || strlen(host) > 253) return FALSE;
    g_auto(GStrv) labels = g_strsplit(host, ".", -1);
    for (guint i = 0; labels[i]; i++) {
        const char *label = labels[i];
        gsize n = strlen(label);
        if (!n || n > 63 || *label == '-' || label[n - 1] == '-') return FALSE;
        for (const char *p = label; *p; p++)
            if (!g_ascii_isalnum(*p) && *p != '-') return FALSE;
        if (!labels[i+1]) {
            if (n < 2) return FALSE;
            if (g_str_has_prefix(label, "xn--")) return TRUE;
            for (const char *p = label; *p; p++)
                if (!g_ascii_isalpha(*p)) return FALSE;
        }
    }
    return TRUE;
}

static char *local_file(const char *text) {
    g_autofree char *path = NULL;
    if (g_str_has_prefix(text, "~/"))
        path = g_build_filename(g_get_home_dir(), text + 2, NULL);
    else if (*text == '/')
        path = g_strdup(text);
    else {
        g_autofree char *host = NULL;
        path = g_filename_from_uri(text, &host, NULL);
        if (host && *host && g_ascii_strcasecmp(host, "localhost")) return NULL;
    }
    if (!path || !g_file_test(path, G_FILE_TEST_IS_REGULAR)) return NULL;
    return g_filename_to_uri(path, NULL, NULL);
}

static char *resolve(const char *input, const char *engine, gboolean allow_files, gboolean search) {
    g_autofree char *text = g_strdup(input ? input : "");
    g_strstrip(text);
    if (!*text || !g_ascii_strcasecmp(text, "about:blank")) return g_strdup("about:blank");
    if (g_str_has_prefix(text, "~/") || (*text == '/' && text[1] != '/') ||
        !g_ascii_strncasecmp(text, "file:", 5))
        return allow_files ? local_file(text) : NULL;
    if (strpbrk(text, "\r\n\t")) return NULL;

    gboolean explicit_web = address_is_web(text);
    const char *bare = g_str_has_prefix(text, "//") ? text + 2 : text;
    const char *colon = strchr(bare, ':');
    if (!explicit_web && colon && g_uri_peek_scheme(bare)) {
        g_autofree char *before = g_strndup(bare, colon - bare);
        if (g_str_has_prefix(text, "site:") || g_str_has_prefix(text, "filetype:") ||
                   g_str_has_prefix(text, "intitle:") || g_str_has_prefix(text, "inurl:")) {
            return search ? address_search(text, engine) : NULL;
        }
        if (!looks_like_host(before) || !g_ascii_isdigit(colon[1])) return NULL;
    }
    if (!explicit_web && strchr(bare, ' ')) return search ? address_search(text, engine) : NULL;

    g_autofree char *candidate = explicit_web ? g_strdup(text) : g_strconcat("https://", bare, NULL);
    g_autoptr(GUri) parsed = g_uri_parse(candidate, G_URI_FLAGS_ENCODED, NULL);
    const char *host = parsed ? g_uri_get_host(parsed) : NULL;
    if (parsed && g_uri_get_userinfo(parsed)) {
        if (explicit_web || strchr(g_uri_get_userinfo(parsed), ':')) return NULL;
        return search ? address_search(text, engine) : NULL;
    }
    if (!host || !*host || strpbrk(host, " \\")) {
        if (explicit_web || colon) return NULL;
        return search ? address_search(text, engine) : NULL;
    }
    if (!explicit_web && !looks_like_host(host))
        return search ? address_search(text, engine) : NULL;
    const char *scheme = explicit_web ? g_uri_get_scheme(parsed) :
                         local_host(host) ? "http" : "https";
    if (g_str_equal(host, "0.0.0.0")) host = "localhost";
    return g_uri_join(G_URI_FLAGS_ENCODED, scheme, NULL, host, g_uri_get_port(parsed),
                      g_uri_get_path(parsed), g_uri_get_query(parsed), g_uri_get_fragment(parsed));
}

char *address_resolve(const char *input, const char *engine, gboolean allow_files) {
    return resolve(input, engine, allow_files, TRUE);
}

char *address_web_only(const char *input) {
    g_autofree char *url = resolve(input, NULL, FALSE, FALSE);
    return address_is_web(url) ? g_steal_pointer(&url) : NULL;
}

char *address_site(const char *uri) {
    if (!address_is_web(uri)) return NULL;
    g_autoptr(GUri) parsed = g_uri_parse(uri, G_URI_FLAGS_ENCODED, NULL);
    const char *host = parsed ? g_uri_get_host(parsed) : NULL;
    if (!host || !*host) return NULL;
    if (!g_ascii_strncasecmp(host, "www.", 4)) host += 4;
    g_autofree char *name = strchr(host, ':') ? g_strdup_printf("[%s]", host) : g_strdup(host);
    int port = g_uri_get_port(parsed);
    int standard = g_str_equal(g_uri_get_scheme(parsed), "https") ? 443 : 80;
    return port == -1 || port == standard ? g_strdup(name) : g_strdup_printf("%s:%d", name, port);
}
