#include "preferences.h"
#include "address.h"
#include "shortcuts.h"

#include <string.h>

static const char *const engines[] = {"DuckDuckGo", "Google", "Brave", "Bing", "Ecosia",
                                      "Kagi", "Startpage", "Qwant", "Custom", NULL};
static const char *const startup_modes[] = {"restore", "homepage", "blank", NULL};
typedef enum { BROWSING, TABS, APPEARANCE, PRIVACY, KEYS, N_SECTIONS } Section;
static const char *const titles[] = {"Browsing", "Tabs", "Appearance", "Privacy", "Shortcuts"};
static const char *const icons[] = {"system-search-symbolic", "tab-new-symbolic",
    "applications-graphics-symbolic", "security-high-symbolic", "input-keyboard-symbolic"};

typedef struct {
    GtkWindow *window;
    GKeyFile *state;
    PreferencesApplied applied;
    gpointer data;
    GtkWidget *search, *nav, *scroll, *empty, *error;
    GtkWidget *section[N_SECTIONS];
    GtkWidget *engine, *custom_search, *custom_suggest, *online;
    GtkWidget *homepage, *startup, *new_tabs, *sleep, *appearance;
    GtkWidget *sidebar, *address, *icons, *popups, *gestures;
    GtkWidget *history, *local, *preview;
    ShortcutMap shortcuts;
    GtkWidget *record[CMD_COUNT];
    BrowserCommand recording;
} Preferences;

static int selection(const char *const *values, const char *value) {
    for (int i = 0; values[i]; i++)
        if (g_strcmp0(values[i], value) == 0) return i;
    return 0;
}

static const char *entry_text(GtkWidget *entry) {
    return gtk_editable_get_text(GTK_EDITABLE(entry));
}

static guint selected(GtkWidget *drop) {
    return gtk_drop_down_get_selected(GTK_DROP_DOWN(drop));
}

static gboolean enabled(GtkWidget *toggle) {
    return gtk_switch_get_active(GTK_SWITCH(toggle));
}

static gboolean flag(Preferences *prefs, const char *key) {
    return g_key_file_get_boolean(prefs->state, "settings", key, NULL);
}

static void message(Preferences *prefs, const char *text) {
    gtk_label_set_text(GTK_LABEL(prefs->error), text ? text : "");
    gtk_widget_set_visible(prefs->error, text != NULL);
}

static GtkWidget *label(const char *text, const char *style) {
    GtkWidget *widget = gtk_label_new(text);
    gtk_label_set_xalign(GTK_LABEL(widget), 0);
    gtk_label_set_wrap(GTK_LABEL(widget), TRUE);
    gtk_label_set_wrap_mode(GTK_LABEL(widget), PANGO_WRAP_WORD_CHAR);
    if (style) gtk_widget_add_css_class(widget, style);
    return widget;
}

static void spacing(GtkWidget *widget, int x, int y) {
    gtk_widget_set_margin_start(widget, x);
    gtk_widget_set_margin_end(widget, x);
    gtk_widget_set_margin_top(widget, y);
    gtk_widget_set_margin_bottom(widget, y);
}

static GtkWidget *row(Preferences *prefs, Section section, const char *title,
                      const char *detail, GtkWidget *input) {
    gboolean wide = GTK_IS_ENTRY(input);
    GtkWidget *line = gtk_box_new(wide ? GTK_ORIENTATION_VERTICAL : GTK_ORIENTATION_HORIZONTAL,
                                   wide ? 6 : 16);
    GtkWidget *labels = gtk_box_new(GTK_ORIENTATION_VERTICAL, 3);
    gtk_widget_set_hexpand(labels, TRUE);
    gtk_widget_set_valign(labels, GTK_ALIGN_CENTER);
    gtk_box_append(GTK_BOX(labels), label(title, "heading"));
    if (detail) gtk_box_append(GTK_BOX(labels), label(detail, "dim-label"));
    gtk_box_append(GTK_BOX(line), labels);
    gtk_widget_set_valign(input, GTK_ALIGN_CENTER);
    gtk_accessible_update_property(GTK_ACCESSIBLE(input), GTK_ACCESSIBLE_PROPERTY_LABEL, title, -1);
    gtk_box_append(GTK_BOX(line), input);
    gtk_box_append(GTK_BOX(prefs->section[section]), line);
    g_autofree char *terms = g_strjoin(" ", titles[section], title, detail ? detail : "", NULL);
    g_object_set_data_full(G_OBJECT(line), "terms", g_utf8_casefold(terms, -1), g_free);
    return input;
}

static GtkWidget *toggle(Preferences *prefs, Section section, const char *title,
                         const char *detail, gboolean active) {
    GtkWidget *widget = gtk_switch_new();
    gtk_switch_set_active(GTK_SWITCH(widget), active);
    return row(prefs, section, title, detail, widget);
}

static GtkWidget *choice(Preferences *prefs, Section section, const char *title, const char *detail,
                         const char *const *choices, guint index) {
    GtkWidget *widget = gtk_drop_down_new_from_strings(choices);
    gtk_drop_down_set_selected(GTK_DROP_DOWN(widget), index < g_strv_length((char **)choices) ? index : 0);
    return row(prefs, section, title, detail, widget);
}

static GtkWidget *entry(Preferences *prefs, const char *title, const char *detail,
                        const char *key, const char *placeholder) {
    g_autofree char *value = g_key_file_get_string(prefs->state, "settings", key, NULL);
    GtkWidget *widget = gtk_entry_new();
    gtk_widget_set_name(widget, key);
    gtk_entry_set_placeholder_text(GTK_ENTRY(widget), placeholder);
    if (value) gtk_editable_set_text(GTK_EDITABLE(widget), value);
    return row(prefs, BROWSING, title, detail, widget);
}

static void filter_rows(Preferences *prefs) {
    GtkListBoxRow *active = gtk_list_box_get_selected_row(GTK_LIST_BOX(prefs->nav));
    int page = active ? gtk_list_box_row_get_index(active) : 0;
    g_autofree char *text = g_utf8_casefold(entry_text(prefs->search), -1);
    g_auto(GStrv) words = g_strsplit_set(g_strstrip(text), " \t", -1);
    gboolean found = FALSE;
    for (int i = 0; i < N_SECTIONS; i++) {
        GtkWidget *block = prefs->section[i];
        gboolean any = FALSE;
        for (GtkWidget *child = gtk_widget_get_first_child(block); child;
             child = gtk_widget_get_next_sibling(child)) {
            const char *terms = g_object_get_data(G_OBJECT(child), "terms");
            if (!terms) continue;
            gboolean match = words[0] || page == i;
            for (int w = 0; match && words[w]; w++) match = strstr(terms, words[w]) != NULL;
            if (!words[0] && selected(prefs->engine) != G_N_ELEMENTS(engines) - 2 &&
                (child == gtk_widget_get_parent(prefs->custom_search) ||
                 child == gtk_widget_get_parent(prefs->custom_suggest))) match = FALSE;
            gtk_widget_set_visible(child, match);
            any |= match;
        }
        gtk_widget_set_visible(block, any);
        found |= any;
    }
    gtk_widget_set_visible(prefs->empty, !found);
    gtk_adjustment_set_value(gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(prefs->scroll)), 0);
}

static void end_recording(Preferences *prefs) {
    if (prefs->recording == CMD_NONE) return;
    GtkWidget *button = prefs->record[prefs->recording];
    g_autofree char *text = shortcut_label(&prefs->shortcuts, prefs->recording);
    gtk_button_set_label(GTK_BUTTON(button), text);
    gtk_widget_remove_css_class(button, "suggested-action");
    prefs->recording = CMD_NONE;
    message(prefs, NULL);
}

static void select_section(GtkListBox *list, GtkListBoxRow *item, Preferences *prefs) {
    (void)list;
    if (!item) return;
    end_recording(prefs);
    gtk_editable_set_text(GTK_EDITABLE(prefs->search), "");
    filter_rows(prefs);
}

static void record_key(GtkButton *button, Preferences *prefs) {
    BrowserCommand command = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(button), "command"));
    gboolean stop = command == prefs->recording;
    end_recording(prefs);
    if (stop) return;
    prefs->recording = command;
    gtk_button_set_label(button, "Press keys…");
    gtk_widget_add_css_class(GTK_WIDGET(button), "suggested-action");
    message(prefs, "Press a shortcut or Esc to cancel.");
}

static void defaults(GtkButton *button, Preferences *prefs) {
    (void)button;
    end_recording(prefs);
    shortcuts_defaults(&prefs->shortcuts);
    for (int i = 0; i < CMD_COUNT; i++) {
        g_autofree char *text = shortcut_label(&prefs->shortcuts, i);
        gtk_button_set_label(GTK_BUTTON(prefs->record[i]), text);
    }
    message(prefs, NULL);
}

static gboolean pressed(GtkEventControllerKey *controller, guint key, guint code,
                        GdkModifierType state, Preferences *prefs) {
    (void)code;
    if (prefs->recording != CMD_NONE) {
        if (key == GDK_KEY_Escape) {
            end_recording(prefs);
            return TRUE;
        }
        GdkEvent *event = gtk_event_controller_get_current_event(GTK_EVENT_CONTROLLER(controller));
        if (event && gdk_key_event_is_modifier(event)) return TRUE;
        KeyBinding binding = shortcut_binding(key, state);
        g_autofree char *problem = shortcut_problem(&prefs->shortcuts, prefs->recording, binding);
        if (problem) message(prefs, problem);
        else {
            prefs->shortcuts.bindings[prefs->recording] = binding;
            end_recording(prefs);
        }
        return TRUE;
    }
    if ((state & gtk_accelerator_get_default_mod_mask()) == GDK_CONTROL_MASK && key == GDK_KEY_f) {
        gtk_widget_grab_focus(prefs->search);
        gtk_editable_select_region(GTK_EDITABLE(prefs->search), 0, -1);
        return TRUE;
    }
    if (key != GDK_KEY_Escape) return FALSE;
    if (*entry_text(prefs->search)) gtk_editable_set_text(GTK_EDITABLE(prefs->search), "");
    else gtk_window_destroy(prefs->window);
    return TRUE;
}

static void invalid(Preferences *prefs, GtkWidget *entry, const char *error) {
    gtk_editable_set_text(GTK_EDITABLE(prefs->search), "");
    GtkListBox *nav = GTK_LIST_BOX(prefs->nav);
    gtk_list_box_select_row(nav, gtk_list_box_get_row_at_index(nav, BROWSING));
    message(prefs, error);
    gtk_widget_grab_focus(entry);
}

static void save(GtkButton *button, Preferences *prefs) {
    (void)button;
    end_recording(prefs);
    const char *engine = engines[selected(prefs->engine)];
    gboolean custom = g_str_equal(engine, "Custom");
    g_autofree char *search = address_template(entry_text(prefs->custom_search), FALSE);
    g_autofree char *suggest = address_template(entry_text(prefs->custom_suggest), TRUE);
    if (custom && !search) {
        invalid(prefs, prefs->custom_search, "Use a web address with %s in its path or query.");
        return;
    }
    if (custom && *entry_text(prefs->custom_suggest) && !suggest) {
        invalid(prefs, prefs->custom_suggest, "Use an HTTPS address containing %s or leave suggestions blank.");
        return;
    }
    const char *raw = entry_text(prefs->homepage);
    g_autofree char *home = *raw ? address_resolve(raw, custom ? search : engine, TRUE) : g_strdup("");
    if (!home) {
        invalid(prefs, prefs->homepage, "Check the homepage address or local file path.");
        return;
    }

    GKeyFile *state = prefs->state;
    g_key_file_set_string(state, "settings", "search-engine", engine);
    g_key_file_set_string(state, "settings", "custom-search", search ? search : "");
    g_key_file_set_string(state, "settings", "custom-suggest", suggest ? suggest : "");
    g_key_file_set_string(state, "settings", "homepage", home);
    g_key_file_set_string(state, "settings", "startup-mode", startup_modes[selected(prefs->startup)]);
    g_key_file_set_boolean(state, "settings", "homepage-new-tabs", enabled(prefs->new_tabs));
    g_key_file_set_boolean(state, "settings", "suggest-online", enabled(prefs->online));
    g_key_file_set_boolean(state, "settings", "hide-saved", !enabled(prefs->local));
    g_key_file_set_boolean(state, "settings", "pause-history", !enabled(prefs->history));
    g_key_file_set_boolean(state, "settings", "disable-gestures", !enabled(prefs->gestures));
    g_key_file_set_boolean(state, "settings", "disable-link-preview", !enabled(prefs->preview));
    g_key_file_set_boolean(state, "settings", "allow-popups", enabled(prefs->popups));
    g_key_file_set_integer(state, "settings", "sleep-pace", selected(prefs->sleep));
    g_key_file_set_integer(state, "settings", "appearance", selected(prefs->appearance));
    g_key_file_set_boolean(state, "settings", "show-address", enabled(prefs->address));
    g_key_file_set_boolean(state, "settings", "icons-only", enabled(prefs->icons));
    g_key_file_set_boolean(state, "settings", "tabs-on-top", selected(prefs->sidebar) == 2);
    if (selected(prefs->sidebar) != 2)
        g_key_file_set_boolean(state, "settings", "sidebar-right", selected(prefs->sidebar) == 1);
    shortcuts_save(&prefs->shortcuts, state);
    prefs->applied(prefs->data);
    gtk_window_destroy(prefs->window);
}

void preferences_appearance(GKeyFile *state) {
    GtkSettings *settings = gtk_settings_get_default();
    if (!settings) return;
    int mode = g_key_file_get_integer(state, "settings", "appearance", NULL);
    const char *preference = "gtk-application-prefer-dark-theme";
    if (mode == 1 || mode == 2) g_object_set(settings, preference, mode == 2, NULL);
    else gtk_settings_reset_property(settings, preference);
}

static void populate(Preferences *prefs) {
    GKeyFile *state = prefs->state;
    g_autofree char *name = g_key_file_get_string(state, "settings", "search-engine", NULL);
    prefs->engine = choice(prefs, BROWSING, "Search engine", "Choose a provider or a custom search URL.",
                           engines, selection(engines, name));
    gtk_widget_set_name(prefs->engine, "search-engine");
    prefs->custom_search = entry(prefs, "Custom search URL", "Use %s where the search terms go.",
                                 "custom-search", "https://example.org/search?q=%s");
    prefs->custom_suggest = entry(prefs, "Custom suggestion URL", "Optional HTTPS OpenSearch JSON endpoint.",
                                  "custom-suggest", "https://example.org/suggest?q=%s");
    prefs->online = toggle(prefs, BROWSING, "Suggestions from your search engine",
        "Send search terms as you type in the address field. Always off in private tabs.",
        flag(prefs, "suggest-online"));
    gtk_widget_set_name(prefs->online, "suggest-online");
    prefs->local = toggle(prefs, BROWSING, "Suggest from bookmarks and history",
                          "Show local matches in regular tabs.", !flag(prefs, "hide-saved"));
    prefs->homepage = entry(prefs, "Homepage", "Leave empty for a blank page.",
                            "homepage", "https://example.org");
    const char *options[] = {"Restore session", "Open homepage", "New tab", NULL};
    g_autofree char *startup = g_key_file_get_string(state, "settings", "startup-mode", NULL);
    prefs->startup = choice(prefs, TABS, "At startup", "Choose the pages to open when Search starts.",
                            options, selection(startup_modes, startup));
    prefs->new_tabs = toggle(prefs, TABS, "Use homepage for new tabs", NULL,
                             flag(prefs, "homepage-new-tabs"));
    const char *paces[] = {"30 minutes", "10 minutes", "2 hours", "Never", NULL};
    prefs->sleep = choice(prefs, TABS, "Put idle tabs to sleep",
        "Release memory after a period of inactivity. Playing media and edited pages stay awake.",
        paces, g_key_file_get_integer(state, "settings", "sleep-pace", NULL));
    prefs->preview = toggle(prefs, TABS, "Preview links with Shift-click",
        "Read a page over the current tab. Press Esc to dismiss it or Ctrl+Enter to keep it.",
        !flag(prefs, "disable-link-preview"));
    prefs->gestures = toggle(prefs, TABS, "Swipe to go back and forward",
        "Use trackpad gestures to navigate.", !flag(prefs, "disable-gestures"));

    const char *modes[] = {"System", "Light", "Dark", NULL};
    prefs->appearance = choice(prefs, APPEARANCE, "Color scheme", "Choose a light or dark GTK theme preference.",
                               modes, g_key_file_get_integer(state, "settings", "appearance", NULL));
    const char *positions[] = {"Left", "Right", "Top", NULL};
    prefs->sidebar = choice(prefs, APPEARANCE, "Tab position", "Place tabs in a sidebar or across the top.",
        positions, flag(prefs, "tabs-on-top") ? 2 : flag(prefs, "sidebar-right") ? 1 : 0);
    prefs->icons = toggle(prefs, APPEARANCE, "Icons only", "Narrow the sidebar and hide tab titles.",
                          flag(prefs, "icons-only"));
    prefs->address = toggle(prefs, APPEARANCE, "Always show address",
        "Keep the site name visible when there is room.", flag(prefs, "show-address"));
    prefs->history = toggle(prefs, PRIVACY, "Save browsing history",
        "Turning this off stops new visits from being added. Existing history and session tabs remain.",
        !flag(prefs, "pause-history"));
    prefs->popups = toggle(prefs, PRIVACY, "Allow pop-ups",
        "Let websites request new tabs without a click.", flag(prefs, "allow-popups"));

    GtkWidget *reset = gtk_button_new_with_label("Restore defaults");
    row(prefs, KEYS, "Keyboard shortcuts", "Select a shortcut, then press the new keys.", reset);
    g_signal_connect(reset, "clicked", G_CALLBACK(defaults), prefs);
    shortcuts_load(&prefs->shortcuts, state);
    for (int i = 0; i < CMD_COUNT; i++) {
        g_autofree char *text = shortcut_label(&prefs->shortcuts, i);
        GtkWidget *button = gtk_button_new_with_label(text);
        prefs->record[i] = row(prefs, KEYS, shortcut_info[i].title, NULL, button);
        gtk_widget_set_name(button, shortcut_info[i].key);
        gtk_widget_set_size_request(button, 135, -1);
        g_object_set_data(G_OBJECT(button), "command", GINT_TO_POINTER(i));
        g_signal_connect(button, "clicked", G_CALLBACK(record_key), prefs);
    }
}

GtkWindow *preferences_show(GtkWindow *parent, GKeyFile *state,
                            PreferencesApplied applied, gpointer data) {
    Preferences *prefs = g_new0(Preferences, 1);
    prefs->recording = CMD_NONE;
    prefs->state = state;
    prefs->data = data;
    prefs->applied = applied;
    GtkWindow *window = GTK_WINDOW(gtk_window_new());
    prefs->window = window;
    gtk_window_set_title(window, "Settings");
    gtk_window_set_default_size(window, 770, 550);
    gtk_window_set_transient_for(window, parent);
    gtk_window_set_destroy_with_parent(window, TRUE);
    gtk_window_set_modal(window, TRUE);
    g_object_set_data_full(G_OBJECT(window), "preferences", prefs, g_free);
    GtkWidget *root = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_window_set_child(window, root);
    GtkWidget *body = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_widget_set_vexpand(body, TRUE);
    gtk_box_append(GTK_BOX(root), body);
    GtkWidget *left = gtk_box_new(GTK_ORIENTATION_VERTICAL, 12);
    spacing(left, 10, 14);
    gtk_box_append(GTK_BOX(body), left);
    prefs->search = gtk_search_entry_new();
    gtk_widget_set_name(prefs->search, "search-settings");
    g_object_set(prefs->search, "placeholder-text", "Search settings", NULL);
    gtk_box_append(GTK_BOX(left), prefs->search);
    prefs->nav = gtk_list_box_new();
    gtk_widget_add_css_class(prefs->nav, "navigation-sidebar");
    gtk_box_append(GTK_BOX(left), prefs->nav);
    gtk_box_append(GTK_BOX(body), gtk_separator_new(GTK_ORIENTATION_VERTICAL));
    prefs->scroll = gtk_scrolled_window_new();
    gtk_widget_set_hexpand(prefs->scroll, TRUE);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(prefs->scroll), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_box_append(GTK_BOX(body), prefs->scroll);
    GtkWidget *groups = gtk_box_new(GTK_ORIENTATION_VERTICAL, 28);
    spacing(groups, 24, 20);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(prefs->scroll), groups);
    for (int i = 0; i < N_SECTIONS; i++) {
        GtkWidget *nav = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);
        spacing(nav, 8, 8);
        gtk_box_append(GTK_BOX(nav), gtk_image_new_from_icon_name(icons[i]));
        gtk_box_append(GTK_BOX(nav), label(titles[i], NULL));
        gtk_list_box_append(GTK_LIST_BOX(prefs->nav), nav);
        prefs->section[i] = gtk_box_new(GTK_ORIENTATION_VERTICAL, 18);
        gtk_box_append(GTK_BOX(prefs->section[i]), label(titles[i], "title-2"));
        gtk_box_append(GTK_BOX(groups), prefs->section[i]);
    }
    prefs->empty = label("No settings match this search.", "dim-label");
    gtk_box_append(GTK_BOX(groups), prefs->empty);
    populate(prefs);
    gtk_box_append(GTK_BOX(root), gtk_separator_new(GTK_ORIENTATION_HORIZONTAL));
    GtkWidget *footer = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);
    spacing(footer, 14, 12);
    gtk_box_append(GTK_BOX(root), footer);
    GtkWidget *info = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_set_hexpand(info, TRUE);
    prefs->error = label("", NULL);
    gtk_widget_set_name(prefs->error, "settings-message");
    gtk_widget_set_visible(prefs->error, FALSE);
    gtk_box_append(GTK_BOX(info), prefs->error);
    gtk_box_append(GTK_BOX(footer), info);
    GtkWidget *cancel = gtk_button_new_with_label("Cancel");
    g_signal_connect_swapped(cancel, "clicked", G_CALLBACK(gtk_window_destroy), window);
    GtkWidget *apply = gtk_button_new_with_label("Save");
    gtk_widget_set_name(apply, "settings-save");
    gtk_widget_add_css_class(apply, "suggested-action");
    gtk_box_append(GTK_BOX(footer), cancel);
    gtk_box_append(GTK_BOX(footer), apply);
    g_signal_connect(apply, "clicked", G_CALLBACK(save), prefs);
    GtkEventController *controller = gtk_event_controller_key_new();
    gtk_event_controller_set_propagation_phase(controller, GTK_PHASE_CAPTURE);
    g_signal_connect(controller, "key-pressed", G_CALLBACK(pressed), prefs);
    gtk_widget_add_controller(GTK_WIDGET(window), controller);
    g_signal_connect_swapped(prefs->search, "changed", G_CALLBACK(filter_rows), prefs);
    g_signal_connect_swapped(prefs->engine, "notify::selected", G_CALLBACK(filter_rows), prefs);
    g_signal_connect(prefs->nav, "row-selected", G_CALLBACK(select_section), prefs);
    g_signal_connect(prefs->nav, "row-activated", G_CALLBACK(select_section), prefs);
    GtkListBox *nav = GTK_LIST_BOX(prefs->nav);
    gtk_list_box_select_row(nav, gtk_list_box_get_row_at_index(nav, BROWSING));
    filter_rows(prefs);
    gtk_window_present(window);
    return window;
}
