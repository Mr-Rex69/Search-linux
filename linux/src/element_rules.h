#pragma once

#include <glib.h>

char *site_group_for_uri(const char *uri);
gboolean element_selector_safe(const char *selector);
GStrv element_rules_read(GKeyFile *state, const char *group);
gboolean element_rule_add(GKeyFile *state, const char *group, const char *selector);
gboolean element_rule_remove(GKeyFile *state, const char *group, const char *selector);
char *element_rules_css(GKeyFile *state, const char *group);
