#ifndef SEARCH_LINUX_FILTERS_H
#define SEARCH_LINUX_FILTERS_H

#include <glib.h>

typedef struct {
    guint accepted;
    guint skipped;
} FilterParseStats;

/* Converts the deliberately limited ABP network-rule subset to WebKit JSON.
 * Supported: ||example.com^ and ||example.com^$third-party.
 * Unsupported syntax is counted as skipped, never silently broadened.
 */
char *filters_convert_abp(const char *contents, FilterParseStats *stats);

#endif
