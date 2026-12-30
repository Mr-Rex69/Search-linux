#define _GNU_SOURCE
#include "extensions_runtime.h"
#include "extensions.h"

#include <gio/gio.h>
#include <string.h>
#include <archive.h>
#include <archive_entry.h>
#include <errno.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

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



static gboolean zip_path_is_safe(const char *path) {
    if (!path || !*path || !g_utf8_validate(path, -1, NULL) ||
        g_path_is_absolute(path) || strchr(path, '\\')) return FALSE;
    char **parts = g_strsplit(path, "/", -1);
    gboolean safe = TRUE;
    for (guint i = 0; parts[i]; i++) {
        if (g_str_equal(parts[i], ".") || g_str_equal(parts[i], "..") ||
            (parts[i][0] == '\0' && parts[i + 1] != NULL)) {
            safe = FALSE;
            break;
        }
    }
    g_strfreev(parts);
    return safe;
}

static gboolean zip_write_all(int fd, const void *buffer, gsize length) {
    const guint8 *bytes = buffer;
    while (length > 0) {
        ssize_t written = write(fd, bytes, length);
        if (written < 0 && errno == EINTR) continue;
        if (written <= 0) return FALSE;
        bytes += written;
        length -= (gsize)written;
    }
    return TRUE;
}

static gboolean zip_extract_entry(struct archive *reader,
                                  struct archive_entry *entry,
                                  const char *destination,
                                  guint *file_count,
                                  guint64 *total_bytes,
                                  GError **error) {
    const char *relative = archive_entry_pathname_utf8(entry);
    if (!relative) relative = archive_entry_pathname(entry);
    if (!zip_path_is_safe(relative)) {
        g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_INVALID_FILENAME,
                            "ZIP contains an unsafe path.");
        return FALSE;
    }
    if (++*file_count > EXTENSION_MAX_FILES) {
        g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_TOO_MANY_OPEN_FILES,
                            "ZIP exceeds the 1000-entry limit.");
        return FALSE;
    }
    if (archive_entry_symlink(entry) || archive_entry_hardlink(entry)) {
        g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA,
                            "ZIP symlinks and hard links are not allowed.");
        return FALSE;
    }
    mode_t type = archive_entry_filetype(entry);
    if (type != AE_IFDIR && type != AE_IFREG) {
        g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA,
                            "ZIP contains a special or unsupported file.");
        return FALSE;
    }

    char *target = g_build_filename(destination, relative, NULL);
    if (type == AE_IFDIR) {
        gboolean ok = g_mkdir_with_parents(target, 0700) == 0;
        struct stat st;
        if (ok) ok = lstat(target, &st) == 0 && S_ISDIR(st.st_mode) && !S_ISLNK(st.st_mode);
        if (!ok)
            g_set_error(error, G_IO_ERROR, G_IO_ERROR_FAILED,
                        "Could not safely create ZIP directory '%s'.", relative);
        g_free(target);
        return ok;
    }

    la_int64_t declared_size = archive_entry_size(entry);
    if (declared_size < 0 ||
        (guint64)declared_size > EXTENSION_MAX_BYTES ||
        *total_bytes + (guint64)declared_size > EXTENSION_MAX_BYTES) {
        g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_NO_SPACE,
                            "ZIP exceeds the 50 MiB uncompressed size limit.");
        g_free(target);
        return FALSE;
    }
    char *parent = g_path_get_dirname(target);
    gboolean parent_ok = g_mkdir_with_parents(parent, 0700) == 0;
    g_free(parent);
    if (!parent_ok) {
        g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_FAILED,
                            "Could not create ZIP extraction directory.");
        g_free(target);
        return FALSE;
    }
    int fd = open(target, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600);
    if (fd < 0) {
        g_set_error(error, G_IO_ERROR, g_io_error_from_errno(errno),
                    "Could not create ZIP file '%s': %s.", relative, g_strerror(errno));
        g_free(target);
        return FALSE;
    }
    guint64 written_total = 0;
    gboolean ok = TRUE;
    char buffer[16384];
    for (;;) {
        la_ssize_t amount = archive_read_data(reader, buffer, sizeof(buffer));
        if (amount == 0) break;
        if (amount < 0) {
            g_set_error(error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA,
                        "Could not decompress ZIP file '%s'.", relative);
            ok = FALSE;
            break;
        }
        if (*total_bytes + (guint64)amount > EXTENSION_MAX_BYTES ||
            written_total + (guint64)amount > (guint64)declared_size) {
            g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_NO_SPACE,
                                "ZIP data exceeds its declared size or the 50 MiB limit.");
            ok = FALSE;
            break;
        }
        if (!zip_write_all(fd, buffer, (gsize)amount)) {
            g_set_error(error, G_IO_ERROR, g_io_error_from_errno(errno),
                        "Could not write ZIP file '%s'.", relative);
            ok = FALSE;
            break;
        }
        written_total += (guint64)amount;
        *total_bytes += (guint64)amount;
    }
    if (close(fd) != 0 && ok) {
        g_set_error(error, G_IO_ERROR, g_io_error_from_errno(errno),
                    "Could not close ZIP file '%s'.", relative);
        ok = FALSE;
    }
    if (ok && written_total != (guint64)declared_size) {
        g_set_error(error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA,
                    "ZIP file '%s' has an unexpected decompressed size.", relative);
        ok = FALSE;
    }
    g_free(target);
    return ok;
}

static char *zip_find_extension_root(const char *directory) {
    char *manifest = g_build_filename(directory, "manifest.json", NULL);
    if (g_file_test(manifest, G_FILE_TEST_IS_REGULAR)) {
        g_free(manifest);
        return g_strdup(directory);
    }
    g_free(manifest);
    GDir *dir = g_dir_open(directory, 0, NULL);
    if (!dir) return g_strdup(directory);
    const char *name;
    char *only_directory = NULL;
    guint entries = 0;
    while ((name = g_dir_read_name(dir))) {
        entries++;
        char *child = g_build_filename(directory, name, NULL);
        if (entries == 1 && g_file_test(child, G_FILE_TEST_IS_DIR))
            only_directory = g_strdup(child);
        else {
            g_free(only_directory);
            only_directory = NULL;
        }
        g_free(child);
        if (entries > 1) break;
    }
    g_dir_close(dir);
    if (entries == 1 && only_directory) return only_directory;
    g_free(only_directory);
    return g_strdup(directory);
}

char *browser_extension_install_zip(const char *zip_path,
                                    const char *extensions_directory,
                                    GError **error) {
    g_return_val_if_fail(zip_path && extensions_directory, NULL);
    char *temporary = g_dir_make_tmp("search-linux-extension-zip-XXXXXX", error);
    if (!temporary) return NULL;

    struct archive *reader = archive_read_new();
    archive_read_support_filter_all(reader);
    archive_read_support_format_zip(reader);
    gboolean ok = archive_read_open_filename(reader, zip_path, 10240) == ARCHIVE_OK;
    if (!ok)
        g_set_error(error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA,
                    "Could not open ZIP archive: %s", archive_error_string(reader));
    guint file_count = 0;
    guint64 total_bytes = 0;
    struct archive_entry *entry = NULL;
    while (ok) {
        int status = archive_read_next_header(reader, &entry);
        if (status == ARCHIVE_EOF) break;
        if (status != ARCHIVE_OK) {
            g_set_error(error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA,
                        "Could not read ZIP archive: %s", archive_error_string(reader));
            ok = FALSE;
            break;
        }
        ok = zip_extract_entry(reader, entry, temporary,
                               &file_count, &total_bytes, error);
        if (!ok) break;
    }
    archive_read_close(reader);
    archive_read_free(reader);

    char *id = NULL;
    if (ok) {
        char *extension_root = zip_find_extension_root(temporary);
        id = browser_extension_install_directory(extension_root,
                                                   extensions_directory, error);
        g_free(extension_root);
    }
    GFile *temporary_file = g_file_new_for_path(temporary);
    remove_tree(temporary_file);
    g_object_unref(temporary_file);
    g_free(temporary);
    return id;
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
