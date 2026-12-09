#ifndef SEARCH_LINUX_EXTENSIONS_RUNTIME_H
#define SEARCH_LINUX_EXTENSIONS_RUNTIME_H

#include <glib.h>

/* Installs an unpacked extension directory into a profile-owned directory.
 * Symlinks and special files are rejected; installation is staged then renamed.
 * Returns the stable SHA-256 extension ID on success. */
char *browser_extension_install_directory(const char *source_directory,
                                          const char *extensions_directory,
                                          GError **error);
char *browser_extension_install_zip(const char *zip_path,
                                    const char *extensions_directory,
                                    GError **error);
gboolean browser_extension_uninstall(const char *extensions_directory,
                                     const char *extension_id,
                                     GError **error);

#endif
