#pragma once

#include <gtk/gtk.h>

typedef void (*PreferencesApplied)(gpointer data);

GtkWindow *preferences_show(GtkWindow *parent, GKeyFile *state,
                            PreferencesApplied applied, gpointer data);
void preferences_appearance(GKeyFile *state);
