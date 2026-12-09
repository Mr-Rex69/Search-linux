#ifndef SEARCH_LINUX_USERSCRIPTS_H
#define SEARCH_LINUX_USERSCRIPTS_H

#include <glib.h>

typedef enum {
    USERSCRIPT_RUN_AT_DOCUMENT_START,
    USERSCRIPT_RUN_AT_DOCUMENT_END
} UserScriptRunAt;

char **userscript_allow_list(const char *source);
char **userscript_block_list(const char *source);
UserScriptRunAt userscript_run_at(const char *source);
char *userscript_metadata_value(const char *source, const char *key);
char **userscript_metadata_values(const char *source, const char *key);
gboolean userscript_source_is_valid(const char *source, gsize length);

#endif
