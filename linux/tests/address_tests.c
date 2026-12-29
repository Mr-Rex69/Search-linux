#include "address.h"

static void check(const char *input, const char *expected) {
    g_autofree char *uri = address_resolve(input, NULL, TRUE);
    g_assert_cmpstr(uri, ==, expected);
}

static void hosts(void) {
    check("  example.org  ", "https://example.org");
    check("example.org/path?a=1#frag", "https://example.org/path?a=1#frag");
    check("HTTP://test/a%20b", "http://test/a%20b");
    check("https://example.org/a b", "https://example.org/a%20b");
    check("example.org:987/foo", "https://example.org:987/foo");
    check("10.io", "https://10.io");
    check("bücher.de", "https://xn--bcher-kva.de");
    check("//example.org", "https://example.org");
    g_autofree char *site = address_site("https://www.example.org:8443/foo");
    g_assert_cmpstr(site, ==, "example.org:8443");
}

static void local(void) {
    check("localhost:5173/page", "http://localhost:5173/page");
    check("127.0.0.1", "http://127.0.0.1");
    check("[::1]:8000", "http://[::1]:8000");
    check("0.0.0.0:8000", "http://localhost:8000");
    check("https://localhost", "https://localhost");
    check("device.home.arpa", "http://device.home.arpa");
    check("172.31.4.2", "http://172.31.4.2");
    check("172.32.4.2", "https://172.32.4.2");
    check("192.168.0.1", "http://192.168.0.1");
    check("10.40.3.1:8000", "http://10.40.3.1:8000");
}

static void searches(void) {
    check("two words", "https://duckduckgo.com/?q=two%20words");
    check("1.2.3", "https://duckduckgo.com/?q=1.2.3");
    check("abc@example.com", "https://duckduckgo.com/?q=abc%40example.com");
    check("site:example.org cats", "https://duckduckgo.com/?q=site%3Aexample.org%20cats");
    g_autofree char *google = address_resolve("a + b?", "Google", FALSE);
    g_assert_cmpstr(google, ==, "https://www.google.com/search?q=a%20%2B%20b%3F");
}

static void invalid_input(void) {
    check("javascript:alert(1)", NULL);
    check("https://name:secret@example.com", NULL);
    check("https://example.org:99999", NULL);
    check("https://example.org\nhttps://example.com", NULL);
    check("about:blank", "about:blank");
    check("file://remote.invalid/foo.html", NULL);
    check("/does/not/exist/search-linux-42", NULL);
    check("ssh://machine/path", NULL);
    g_autofree char *path = g_canonicalize_filename("/bin/sh", NULL);
    g_autofree char *file = address_resolve(path, NULL, TRUE);
    g_assert_nonnull(file);
    g_assert_null(address_resolve(file, NULL, FALSE));
}

int main(int argc, char **argv) {
    g_test_init(&argc, &argv, NULL);
    g_test_add_func("/address/hosts", hosts);
    g_test_add_func("/address/local", local);
    g_test_add_func("/address/searches", searches);
    g_test_add_func("/address/invalid", invalid_input);
    return g_test_run();
}
