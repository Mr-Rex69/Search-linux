#include <webkit/webkit-web-process-extension.h>

static void web_page_created(WebKitWebProcessExtension *extension,
                             WebKitWebPage *page,
                             gpointer user_data) {
    (void)extension;
    (void)user_data;

    const char *uri = webkit_web_page_get_uri(page);
    g_debug("Search Linux native extension observed a page: %s",
            uri ? uri : "(unknown URI)");
}

/*
 * Minimal native extension entry point. This module is a load/ABI smoke-test
 * and lifecycle hook for future trusted native modules; it does not implement
 * browser-extension APIs or inject third-party code.
 */
G_MODULE_EXPORT void
webkit_web_process_extension_initialize(WebKitWebProcessExtension *extension) {
    g_signal_connect(extension, "page-created",
                     G_CALLBACK(web_page_created), NULL);

    WebKitUserMessage *message = webkit_user_message_new(
        "search-linux-native-extension-ready", NULL);
    webkit_web_process_extension_send_message_to_context(
        extension, message, NULL, NULL, NULL);
}
