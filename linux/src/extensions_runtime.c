#include "extensions_runtime.h"
#include "extensions.h"

#include <gio/gio.h>
#include <string.h>

#define EXTENSION_MAX_FILES 1000
#define EXTENSION_MAX_BYTES (50u * 1024u * 1024u)

typedef struct {
    guint files;
    guint64 bytes;
} CopyBudget;

static gboolean copy_tree_safe(GFile *source, GFile *destination,
                               CopyBudget *budget, GError **error) {
    GFileType type = g_file_query_file_type(source, G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS, NULL);
    if (type == G_FILE_TYPE_SYMBOLIC_LINK || type == G_FILE_TYPE_SPECIAL ||
        type == G_FILE_TYPE_UNKNOWN) {
        g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA,
                            "Extension contains a symlink or unsupported file.");
        return FALSE;
    }

    if (type == G_FILE_TYPE_DIRECTORY) {
        if (!g_file_make_directory(destination, NULL, error)) return FALSE;
        GFileEnumerator *enumerator = g_file_enumerate_children(
            source, G_FILE_ATTRIBUTE_STANDARD_NAME "," G_FILE_ATTRIBUTE_STANDARD_TYPE,
            G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS, NULL, error);
        if (!enumerator) return FALSE;

        gboolean ok = TRUE;
        GFileInfo *info = NULL;
        while (ok && (info = g_file_enumerator_next_file(enumerator, NULL, error))) {
            const char *name = g_file_info_get_name(info);
            if (!name || g_str_equal(name, ".") || g_str_equal(name, "..") ||
                strchr(name, G_DIR_SEPARATOR)) {
                g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_INVALID_FILENAME,
                                    "Extension contains an invalid path component.");
                ok = FALSE;
            } else {
                GFile *child_source = g_file_get_child(source, name);
                GFile *child_destination = g_file_get_child(destination, name);
                ok = copy_tree_safe(child_source, child_destination, budget, error);
                g_object_unref(child_source);
                g_object_unref(child_destination);
            }
            g_object_unref(info);
        }
        if (ok && error && *error) ok = FALSE;
        g_object_unref(enumerator);
        return ok;
    }

    if (type != G_FILE_TYPE_REGULAR || ++budget->files > EXTENSION_MAX_FILES) {
        g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_TOO_MANY_OPEN_FILES,
                            "Extension exceeds the file-count limit or contains a non-regular file.");
        return FALSE;
    }

    GFileInfo *info = g_file_query_info(source, G_FILE_ATTRIBUTE_STANDARD_SIZE,
                                        G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS, NULL, error);
    if (!info) return FALSE;
    goffset size = g_file_info_get_size(info);
    g_object_unref(info);
    if (size < 0 || budget->bytes + (guint64)size > EXTENSION_MAX_BYTES) {
        g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_NO_SPACE,
                            "Extension exceeds the 50 MiB installation limit.");
        return FALSE;
    }
    budget->bytes += (guint64)size;
    return g_file_copy(source, destination, G_FILE_COPY_NONE, NULL, NULL, NULL, error);
}

static gboolean remove_tree(GFile *file) {
    GFileType type = g_file_query_file_type(file, G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS, NULL);
    if (type == G_FILE_TYPE_DIRECTORY) {
        GFileEnumerator *enumerator = g_file_enumerate_children(
            file, G_FILE_ATTRIBUTE_STANDARD_NAME,
            G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS, NULL, NULL);
        if (enumerator) {
            GFileInfo *info = NULL;
            while ((info = g_file_enumerator_next_file(enumerator, NULL, NULL))) {
                GFile *child = g_file_get_child(file, g_file_info_get_name(info));
                remove_tree(child);
                g_object_unref(child);
                g_object_unref(info);
            }
            g_object_unref(enumerator);
        }
    }
    return g_file_delete(file, NULL, NULL);
}

char *browser_extension_install_directory(const char *source_directory,
                                          const char *extensions_directory,
                                          GError **error) {
    g_return_val_if_fail(source_directory && extensions_directory, NULL);

    GFile *source = g_file_new_for_path(source_directory);
    if (g_file_query_file_type(source, G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS, NULL) !=
        G_FILE_TYPE_DIRECTORY) {
        g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_NOT_DIRECTORY,
                            "Choose an unpacked extension directory.");
        g_object_unref(source);
        return NULL;
    }

    GFile *manifest_file = g_file_get_child(source, "manifest.json");
    if (g_file_query_file_type(manifest_file, G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS, NULL) !=
        G_FILE_TYPE_REGULAR) {
        g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA,
                            "manifest.json must be a regular file, not a symlink.");
        g_object_unref(manifest_file);
        g_object_unref(source);
        return NULL;
    }
    char *manifest_data = NULL;
    gsize manifest_length = 0;
    if (!g_file_load_contents(manifest_file, NULL, &manifest_data,
                              &manifest_length, NULL, error)) {
        g_object_unref(manifest_file);
        g_object_unref(source);
        return NULL;
    }
    g_object_unref(manifest_file);

    BrowserExtensionManifest *manifest =
        browser_extension_manifest_parse(manifest_data, (gssize)manifest_length, error);
    if (!manifest) {
        g_free(manifest_data);
        g_object_unref(source);
        return NULL;
    }

    char *id = g_compute_checksum_for_string(G_CHECKSUM_SHA256, manifest_data, manifest_length);
    char *short_id = g_strndup(id, 32);
    g_free(id);
    g_free(manifest_data);
    browser_extension_manifest_free(manifest);

    GFile *root = g_file_new_for_path(extensions_directory);
    if (!g_file_make_directory_with_parents(root, NULL, error) &&
        !g_error_matches(error ? *error : NULL, G_IO_ERROR, G_IO_ERROR_EXISTS)) {
        g_object_unref(root);
        g_object_unref(source);
        g_free(short_id);
        return NULL;
    }
    if (error && *error) g_clear_error(error);

    char *stage_name = g_strdup_printf(".install-%s-%u", short_id, g_random_int());
    GFile *stage = g_file_get_child(root, stage_name);
    GFile *target = g_file_get_child(root, short_id);
    CopyBudget budget = {0};
    gboolean ok = copy_tree_safe(source, stage, &budget, error);
    if (ok && g_file_query_exists(target, NULL)) {
        g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_EXISTS,
                            "This extension is already installed.");
        ok = FALSE;
    }
    if (ok) ok = g_file_move(stage, target, G_FILE_COPY_NONE, NULL, NULL, NULL, error);
    if (!ok && g_file_query_exists(stage, NULL))
        remove_tree(stage);

    g_object_unref(stage);
    g_object_unref(target);
    g_object_unref(root);
    g_object_unref(source);
    g_free(stage_name);
    if (!ok) {
        g_free(short_id);
        return NULL;
    }
    return short_id;
}

gboolean browser_extension_uninstall(const char *extensions_directory,
                                     const char *extension_id,
                                     GError **error) {
    if (!extensions_directory || !extension_id || strlen(extension_id) != 32) {
        g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT,
                            "Invalid extension identifier.");
        return FALSE;
    }
    for (const char *p = extension_id; *p; p++) {
        if (!g_ascii_isxdigit(*p)) {
            g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT,
                                "Invalid extension identifier.");
            return FALSE;
        }
    }
    GFile *root = g_file_new_for_path(extensions_directory);
    GFile *target = g_file_get_child(root, extension_id);
    if (!g_file_query_exists(target, NULL)) {
        g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_NOT_FOUND,
                            "Extension is not installed.");
        g_object_unref(target);
        g_object_unref(root);
        return FALSE;
    }
    gboolean ok = remove_tree(target);
    if (!ok)
        g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_FAILED,
                            "Could not remove extension files.");
    g_object_unref(target);
    g_object_unref(root);
    return ok;
}
