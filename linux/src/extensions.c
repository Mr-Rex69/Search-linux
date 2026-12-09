#include "extensions.h"

#include <json-glib/json-glib.h>
#include <string.h>

G_DEFINE_QUARK(search-linux-browser-extension-error-quark,
               browser_extension_error)

static gboolean string_member(JsonObject *object, const char *key,
                              gboolean required, char **value,
                              GError **error) {
    if (!json_object_has_member(object, key)) {
        if (required)
            g_set_error(error, BROWSER_EXTENSION_ERROR,
                        BROWSER_EXTENSION_ERROR_INVALID_MANIFEST,
                        "Manifest is missing required '%s'.", key);
        return !required;
    }

    JsonNode *node = json_object_get_member(object, key);
    if (!JSON_NODE_HOLDS_VALUE(node) ||
        json_node_get_value_type(node) != G_TYPE_STRING) {
        g_set_error(error, BROWSER_EXTENSION_ERROR,
                    BROWSER_EXTENSION_ERROR_INVALID_MANIFEST,
                    "Manifest member '%s' must be a string.", key);
        return FALSE;
    }

    const char *text = json_node_get_string(node);
    if (!text || !*text) {
        g_set_error(error, BROWSER_EXTENSION_ERROR,
                    BROWSER_EXTENSION_ERROR_INVALID_MANIFEST,
                    "Manifest member '%s' must not be empty.", key);
        return FALSE;
    }

    if (value) *value = g_strdup(text);
    return TRUE;
}

static gboolean valid_match_pattern(const char *pattern) {
    if (!pattern || !*pattern) return FALSE;
    if (g_str_equal(pattern, "<all_urls>")) return TRUE;

    const char *authority = NULL;
    if (g_str_has_prefix(pattern, "https://")) authority = pattern + 8;
    else if (g_str_has_prefix(pattern, "http://")) authority = pattern + 7;
    else if (g_str_has_prefix(pattern, "*://")) authority = pattern + 4;
    else return FALSE;

    const char *slash = strchr(authority, '/');
    if (!slash || slash == authority || strchr(slash, '?') ||
        strchr(slash, '#')) return FALSE;

    for (const char *p = authority; p < slash; p++) {
        if (g_ascii_isspace(*p) || *p == '@' || *p == '\\') return FALSE;
    }
    if (strchr(slash, '\\')) return FALSE;

    const char *host_end = slash;
    if (authority[0] == '*' && authority[1] == '.') authority += 2;
    else if (memchr(authority, '*', (gsize)(slash - authority)) &&
             !(slash - authority == 1 && authority[0] == '*'))
        return FALSE;

    if (authority == host_end) return FALSE;
    if (host_end - authority == 1 && authority[0] == '*') return TRUE;
    if (memchr(authority, '*', (gsize)(host_end - authority))) return FALSE;

    for (const char *p = authority; p < host_end; p++) {
        if (!g_ascii_isalnum(*p) && *p != '.' && *p != '-') return FALSE;
    }
    return TRUE;
}

static char **read_string_array(JsonObject *object, const char *key,
                                gboolean optional, GError **error) {
    if (!json_object_has_member(object, key)) {
        if (optional) return g_new0(char *, 1);
        g_set_error(error, BROWSER_EXTENSION_ERROR,
                    BROWSER_EXTENSION_ERROR_INVALID_MANIFEST,
                    "Manifest is missing '%s'.", key);
        return NULL;
    }

    JsonNode *node = json_object_get_member(object, key);
    if (!JSON_NODE_HOLDS_ARRAY(node)) {
        g_set_error(error, BROWSER_EXTENSION_ERROR,
                    BROWSER_EXTENSION_ERROR_INVALID_MANIFEST,
                    "Manifest member '%s' must be an array.", key);
        return NULL;
    }

    JsonArray *array = json_node_get_array(node);
    guint count = json_array_get_length(array);
    char **values = g_new0(char *, count + 1);
    for (guint i = 0; i < count; i++) {
        JsonNode *item = json_array_get_element(array, i);
        if (!JSON_NODE_HOLDS_VALUE(item) ||
            json_node_get_value_type(item) != G_TYPE_STRING ||
            !json_node_get_string(item) || !*json_node_get_string(item)) {
            g_set_error(error, BROWSER_EXTENSION_ERROR,
                        BROWSER_EXTENSION_ERROR_INVALID_MANIFEST,
                        "Manifest member '%s' must contain only non-empty strings.",
                        key);
            g_strfreev(values);
            return NULL;
        }
        values[i] = g_strdup(json_node_get_string(item));
    }
    return values;
}

static gboolean valid_extension_resource_path(const char *path) {
    if (!path || !*path || g_path_is_absolute(path)) return FALSE;
    char **parts = g_strsplit(path, "/", -1);
    gboolean valid = TRUE;
    for (guint i = 0; parts[i]; i++) {
        if (!*parts[i] || g_str_equal(parts[i], ".") ||
            g_str_equal(parts[i], "..") || strchr(parts[i], '\\\\')) {
            valid = FALSE;
            break;
        }
    }
    g_strfreev(parts);
    return valid;
}

static gboolean validate_pattern_array(JsonObject *script, const char *key,
                                        gboolean required, GError **error) {
    char **patterns = read_string_array(script, key, required, error);
    if (!patterns) return !required && (!error || !*error);
    for (guint i = 0; patterns[i]; i++) {
        if (!valid_match_pattern(patterns[i])) {
            g_set_error(error, BROWSER_EXTENSION_ERROR,
                        BROWSER_EXTENSION_ERROR_INVALID_PATTERN,
                        "Unsupported or invalid %s pattern: %s", key, patterns[i]);
            g_strfreev(patterns);
            return FALSE;
        }
    }
    g_strfreev(patterns);
    return TRUE;
}

static gboolean validate_content_scripts(JsonObject *object,
                                         guint *script_count,
                                         GError **error) {
    if (!json_object_has_member(object, "content_scripts")) return TRUE;
    JsonNode *node = json_object_get_member(object, "content_scripts");
    if (!JSON_NODE_HOLDS_ARRAY(node)) {
        g_set_error_literal(error, BROWSER_EXTENSION_ERROR,
                            BROWSER_EXTENSION_ERROR_INVALID_MANIFEST,
                            "'content_scripts' must be an array.");
        return FALSE;
    }

    JsonArray *scripts = json_node_get_array(node);
    *script_count = json_array_get_length(scripts);
    for (guint i = 0; i < *script_count; i++) {
        JsonNode *entry = json_array_get_element(scripts, i);
        if (!JSON_NODE_HOLDS_OBJECT(entry)) {
            g_set_error_literal(error, BROWSER_EXTENSION_ERROR,
                                BROWSER_EXTENSION_ERROR_INVALID_MANIFEST,
                                "Each content script entry must be an object.");
            return FALSE;
        }
        JsonObject *script = json_node_get_object(entry);
        if (!validate_pattern_array(script, "matches", TRUE, error) ||
            !validate_pattern_array(script, "exclude_matches", FALSE, error))
            return FALSE;

        if (json_object_has_member(script, "all_frames")) {
            JsonNode *all_frames = json_object_get_member(script, "all_frames");
            if (!JSON_NODE_HOLDS_VALUE(all_frames) ||
                json_node_get_value_type(all_frames) != G_TYPE_BOOLEAN) {
                g_set_error_literal(error, BROWSER_EXTENSION_ERROR,
                                    BROWSER_EXTENSION_ERROR_INVALID_MANIFEST,
                                    "'all_frames' must be a boolean.");
                return FALSE;
            }
        }
        if (json_object_has_member(script, "run_at")) {
            JsonNode *run_at = json_object_get_member(script, "run_at");
            if (!JSON_NODE_HOLDS_VALUE(run_at) ||
                json_node_get_value_type(run_at) != G_TYPE_STRING) {
                g_set_error_literal(error, BROWSER_EXTENSION_ERROR,
                                    BROWSER_EXTENSION_ERROR_INVALID_MANIFEST,
                                    "'run_at' must be a string.");
                return FALSE;
            }
            const char *value = json_node_get_string(run_at);
            if (g_strcmp0(value, "document_start") != 0 &&
                g_strcmp0(value, "document_end") != 0 &&
                g_strcmp0(value, "document_idle") != 0) {
                g_set_error_literal(error, BROWSER_EXTENSION_ERROR,
                                    BROWSER_EXTENSION_ERROR_INVALID_MANIFEST,
                                    "Unsupported content-script run_at value.");
                return FALSE;
            }
        }

        gboolean has_resource = FALSE;
        const char *file_keys[] = { "js", "css" };
        for (guint k = 0; k < G_N_ELEMENTS(file_keys); k++) {
            if (!json_object_has_member(script, file_keys[k])) continue;
            char **files = read_string_array(script, file_keys[k], TRUE, error);
            if (!files) return FALSE;
            for (guint j = 0; files[j]; j++) {
                if (!valid_extension_resource_path(files[j])) {
                    g_set_error(error, BROWSER_EXTENSION_ERROR,
                                BROWSER_EXTENSION_ERROR_INVALID_MANIFEST,
                                "Invalid extension resource path: %s", files[j]);
                    g_strfreev(files);
                    return FALSE;
                }
                has_resource = TRUE;
            }
            g_strfreev(files);
        }
        if (!has_resource) {
            g_set_error_literal(error, BROWSER_EXTENSION_ERROR,
                                BROWSER_EXTENSION_ERROR_INVALID_MANIFEST,
                                "A content script must declare at least one JS or CSS file.");
            return FALSE;
        }
    }
    return TRUE;
}

BrowserExtensionManifest *browser_extension_manifest_parse(const char *data,
                                                            gssize length,
                                                            GError **error) {
    if (!data || length == 0 || length > 1024 * 1024 ||
        !g_utf8_validate(data, length, NULL)) {
        g_set_error_literal(error, BROWSER_EXTENSION_ERROR,
                            BROWSER_EXTENSION_ERROR_INVALID_MANIFEST,
                            "Manifest must be valid UTF-8 and no larger than 1 MiB.");
        return NULL;
    }

    JsonParser *parser = json_parser_new();
    if (!json_parser_load_from_data(parser, data, length, error)) {
        if (error && *error) {
            GError *cause = *error;
            *error = g_error_new(BROWSER_EXTENSION_ERROR,
                                 BROWSER_EXTENSION_ERROR_INVALID_JSON,
                                 "Could not parse extension manifest: %s",
                                 cause->message);
            g_error_free(cause);
        }
        g_object_unref(parser);
        return NULL;
    }

    JsonNode *root = json_parser_get_root(parser);
    if (!JSON_NODE_HOLDS_OBJECT(root)) {
        g_set_error_literal(error, BROWSER_EXTENSION_ERROR,
                            BROWSER_EXTENSION_ERROR_INVALID_MANIFEST,
                            "Extension manifest root must be a JSON object.");
        g_object_unref(parser);
        return NULL;
    }

    JsonObject *object = json_node_get_object(root);
    BrowserExtensionManifest *manifest = g_new0(BrowserExtensionManifest, 1);
    JsonNode *version_node = json_object_get_member(object, "manifest_version");
    if (!version_node || !JSON_NODE_HOLDS_VALUE(version_node) ||
        json_node_get_value_type(version_node) != G_TYPE_INT64) {
        g_set_error_literal(error, BROWSER_EXTENSION_ERROR,
                            BROWSER_EXTENSION_ERROR_INVALID_MANIFEST,
                            "'manifest_version' must be the integer 2 or 3.");
        goto fail;
    }

    gint64 version = json_node_get_int(version_node);
    if (version != 2 && version != 3) {
        g_set_error(error, BROWSER_EXTENSION_ERROR,
                    BROWSER_EXTENSION_ERROR_UNSUPPORTED_VERSION,
                    "Manifest V%lld is not supported; V2 and V3 manifests are recognised.",
                    (long long)version);
        goto fail;
    }
    manifest->manifest_version = (guint)version;

    if (!string_member(object, "name", TRUE, &manifest->name, error) ||
        !string_member(object, "version", TRUE, &manifest->version, error) ||
        !string_member(object, "description", FALSE, &manifest->description, error))
        goto fail;

    manifest->permissions = read_string_array(object, "permissions", TRUE, error);
    if (!manifest->permissions) goto fail;
    manifest->host_permissions = read_string_array(object, "host_permissions", TRUE, error);
    if (!manifest->host_permissions) goto fail;
    for (guint i = 0; manifest->host_permissions[i]; i++) {
        if (!valid_match_pattern(manifest->host_permissions[i])) {
            g_set_error(error, BROWSER_EXTENSION_ERROR,
                        BROWSER_EXTENSION_ERROR_INVALID_PATTERN,
                        "Unsupported or invalid host permission pattern: %s",
                        manifest->host_permissions[i]);
            goto fail;
        }
    }
    if (!validate_content_scripts(object, &manifest->content_script_count, error))
        goto fail;

    g_object_unref(parser);
    return manifest;

fail:
    browser_extension_manifest_free(manifest);
    g_object_unref(parser);
    return NULL;
}

void browser_extension_manifest_free(BrowserExtensionManifest *manifest) {
    if (!manifest) return;
    g_free(manifest->name);
    g_free(manifest->version);
    g_free(manifest->description);
    g_strfreev(manifest->permissions);
    g_strfreev(manifest->host_permissions);
    g_free(manifest);
}
