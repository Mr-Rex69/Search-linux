#ifndef SEARCH_LINUX_EXTENSIONS_H
#define SEARCH_LINUX_EXTENSIONS_H

#include <glib.h>

typedef struct {
    char *name;
    char *version;
    char *description;
    guint manifest_version;
    char **permissions;
    char **host_permissions;
    guint content_script_count;
} BrowserExtensionManifest;

GQuark browser_extension_error_quark(void);
#define BROWSER_EXTENSION_ERROR (browser_extension_error_quark())

typedef enum {
    BROWSER_EXTENSION_ERROR_INVALID_JSON,
    BROWSER_EXTENSION_ERROR_INVALID_MANIFEST,
    BROWSER_EXTENSION_ERROR_UNSUPPORTED_VERSION,
    BROWSER_EXTENSION_ERROR_INVALID_PATTERN
} BrowserExtensionError;

BrowserExtensionManifest *browser_extension_manifest_parse(const char *data,
                                                            gssize length,
                                                            GError **error);
void browser_extension_manifest_free(BrowserExtensionManifest *manifest);

#endif
