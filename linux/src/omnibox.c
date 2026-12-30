#include "omnibox.h"
#include "address.h"

static GtkWidget *pick_label(const char *text) {
    GtkWidget *label = gtk_label_new(text);
    gtk_label_set_ellipsize(GTK_LABEL(label), PANGO_ELLIPSIZE_END);
    gtk_label_set_xalign(GTK_LABEL(label), 0);
    gtk_label_set_single_line_mode(GTK_LABEL(label), TRUE);
    return label;
}

static GtkWidget *pick_row(SearchPick *pick) {
    const char *icons[] = {"tab-new-symbolic", "starred-symbolic",
                            "document-open-recent-symbolic", "system-search-symbolic"};
    const char *sources[] = {"Switch to tab", "Bookmark", "History", "Search"};
    GtkWidget *row = gtk_list_box_row_new();
    GtkWidget *content = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);
    gtk_box_append(GTK_BOX(content), gtk_image_new_from_icon_name(icons[pick->source]));
    GtkWidget *labels = gtk_box_new(GTK_ORIENTATION_VERTICAL, 1);
    gtk_widget_set_hexpand(labels, TRUE);
    gtk_box_append(GTK_BOX(labels), pick_label(pick->title));
    if (pick->source != PICK_ENGINE && g_strcmp0(pick->title, pick->uri) &&
        g_strcmp0(pick->uri, "about:blank")) {
        GtkWidget *url = pick_label(pick->uri);
        gtk_widget_add_css_class(url, "dim-label");
        gtk_widget_add_css_class(url, "caption");
        gtk_box_append(GTK_BOX(labels), url);
    }
    gtk_box_append(GTK_BOX(content), labels);
    GtkWidget *source = pick_label(pick->group ? pick->group : sources[pick->source]);
    gtk_label_set_max_width_chars(GTK_LABEL(source), 14);
    gtk_widget_add_css_class(source, "dim-label");
    gtk_box_append(GTK_BOX(content), source);
    gtk_list_box_row_set_child(GTK_LIST_BOX_ROW(row), content);
    return row;
}

static void highlight(Omnibox *box, int index) {
    GtkListBoxRow *row = gtk_list_box_get_row_at_index(GTK_LIST_BOX(box->list), index);
    gtk_list_box_select_row(GTK_LIST_BOX(box->list), row);
    if (!row) return;
    GtkAdjustment *adjustment =
        gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(box->scroll));
    graphene_rect_t bounds;
    if (gtk_widget_compute_bounds(GTK_WIDGET(row), box->list, &bounds))
        gtk_adjustment_clamp_page(adjustment, bounds.origin.y,
                                  bounds.origin.y + bounds.size.height);
}

static void step(Omnibox *box, int direction) {
    int count = box->matches ? (int)box->matches->items->len : 0;
    if (!count) return;
    GtkListBoxRow *row = gtk_list_box_get_selected_row(GTK_LIST_BOX(box->list));
    int current = row ? gtk_list_box_row_get_index(row) : (direction < 0 ? 0 : -1);
    highlight(box, (current + direction + count) % count);
}

static void refresh(Omnibox *box) {
    GtkWidget *child;
    while ((child = gtk_widget_get_first_child(box->list)))
        gtk_list_box_remove(GTK_LIST_BOX(box->list), child);
    g_clear_pointer(&box->matches, suggestions_free);
    const char *text = gtk_editable_get_text(GTK_EDITABLE(box->entry));
    box->matches = box->lookup(box->data, text, box->mode != OMNI_ADDRESS);
    guint count = box->matches->items->len;
    for (guint i = 0; i < count; i++)
        gtk_list_box_append(GTK_LIST_BOX(box->list), pick_row(g_ptr_array_index(box->matches->items, i)));
    gtk_widget_set_visible(box->scroll, count > 0);
    gtk_widget_set_visible(box->empty, !count && box->mode == OMNI_TABS);
    gtk_adjustment_set_value(gtk_scrolled_window_get_vadjustment(
        GTK_SCROLLED_WINDOW(box->scroll)), 0);
    if (box->mode != OMNI_ADDRESS && count) highlight(box, 0);
    else gtk_list_box_unselect_all(GTK_LIST_BOX(box->list));
}

static gboolean can_suggest(Omnibox *box) {
    return omnibox_visible(box) && box->mode == OMNI_ADDRESS && box->matches &&
        !box->matches->private_tab &&
        g_key_file_get_boolean(box->state, "settings", "suggest-online", NULL);
}

static void engine_results(const char *query, GStrv results, gpointer data) {
    Omnibox *box = data;
    if (!can_suggest(box) ||
        g_strcmp0(query, gtk_editable_get_text(GTK_EDITABLE(box->entry)))) return;
    g_autofree char *engine = address_engine(box->state);
    GPtrArray *items = box->matches->items;
    guint first = items->len;
    for (guint i = 0; results[i]; i++)
        suggestions_add_engine(box->matches, results[i], engine);
    /* Appending keeps the user's highlighted local row and scroll position. */
    for (guint i = first; i < items->len; i++)
        gtk_list_box_append(GTK_LIST_BOX(box->list), pick_row(g_ptr_array_index(items, i)));
    gtk_widget_set_visible(box->scroll, items->len > 0);
}

static void changed(GtkEditable *entry, Omnibox *box) {
    if (box->resetting || !omnibox_visible(box)) return;
    engine_suggest_cancel(&box->provider);
    refresh(box);
    if (!can_suggest(box)) return;
    g_autofree char *name = g_key_file_get_string(box->state, "settings", "search-engine", NULL);
    g_autofree char *endpoint = g_key_file_get_string(box->state, "settings", "custom-suggest", NULL);
    engine_suggest_start(&box->provider, gtk_editable_get_text(entry), name ? name : "DuckDuckGo",
                         endpoint, engine_results, box);
}

gboolean omnibox_visible(Omnibox *box) {
    return box->overlay && gtk_widget_get_visible(box->overlay);
}

void omnibox_hide(Omnibox *box) {
    engine_suggest_cancel(&box->provider);
    gtk_widget_set_visible(box->overlay, FALSE);
    g_clear_pointer(&box->matches, suggestions_free);
    gtk_editable_set_text(GTK_EDITABLE(box->entry), "");
    GtkWidget *child;
    while ((child = gtk_widget_get_first_child(box->list)))
        gtk_list_box_remove(GTK_LIST_BOX(box->list), child);
}

static void cancel(GtkButton *button, Omnibox *box) {
    (void)button;
    omnibox_hide(box);
    box->commit(box->data, 0, NULL);
}

static void accept(Omnibox *box, GtkListBoxRow *row) {
    int id = 0;
    g_autofree char *uri = NULL;
    if (!box->matches) return;
    if (row) {
        int index = gtk_list_box_row_get_index(row);
        SearchPick *pick = g_ptr_array_index(box->matches->items, index);
        id = pick->tab_id;
        uri = g_strdup(pick->uri);
    } else if (box->mode == OMNI_ADDRESS) {
        uri = g_strdup(gtk_editable_get_text(GTK_EDITABLE(box->entry)));
    } else return;
    omnibox_hide(box);
    box->commit(box->data, id, uri);
}

static void activated(GtkListBox *list, GtkListBoxRow *row, Omnibox *box) {
    (void)list;
    accept(box, row);
}

static void submitted(GtkEntry *entry, Omnibox *box) {
    (void)entry;
    accept(box, gtk_list_box_get_selected_row(GTK_LIST_BOX(box->list)));
}

void omnibox_open(Omnibox *box, OmniboxMode mode, const char *text) {
    engine_suggest_cancel(&box->provider);
    box->mode = mode;
    gtk_widget_set_visible(box->entry, mode != OMNI_CYCLE);
    gtk_entry_set_placeholder_text(GTK_ENTRY(box->entry),
        mode == OMNI_ADDRESS ? "Search or enter address" : "Search open tabs");
    gtk_entry_set_icon_from_icon_name(GTK_ENTRY(box->entry), GTK_ENTRY_ICON_PRIMARY,
        mode == OMNI_ADDRESS ? "system-search-symbolic" : "tab-new-symbolic");
    gtk_label_set_text(GTK_LABEL(box->hint), mode == OMNI_CYCLE
        ? "Release Ctrl to switch tabs     Esc to cancel"
        : "↑ ↓  Select     Enter  Open     Esc  Cancel");
    int width = gtk_widget_get_width(gtk_widget_get_parent(box->overlay));
    int height = gtk_widget_get_height(gtk_widget_get_parent(box->overlay));
    gtk_widget_set_size_request(box->panel, width > 0 ? CLAMP(width - 40, 240, 570) : 470, -1);
    gtk_scrolled_window_set_max_content_height(GTK_SCROLLED_WINDOW(box->scroll),
        height > 0 ? CLAMP(height - 180, 80, 350) : 300);
    box->resetting = TRUE;
    gtk_editable_set_text(GTK_EDITABLE(box->entry), text ? text : "");
    box->resetting = FALSE;
    gtk_widget_set_visible(box->overlay, TRUE);
    refresh(box);
    if (mode != OMNI_CYCLE) {
        gtk_widget_grab_focus(box->entry);
        gtk_editable_select_region(GTK_EDITABLE(box->entry), 0, -1);
    } else {
        gtk_widget_grab_focus(box->panel);
    }
}

gboolean omnibox_key(Omnibox *box, guint keyval, GdkModifierType modifiers) {
    if ((keyval == GDK_KEY_Tab || keyval == GDK_KEY_ISO_Left_Tab) &&
        (modifiers == GDK_CONTROL_MASK || modifiers == (GDK_CONTROL_MASK | GDK_SHIFT_MASK))) {
        if (!omnibox_visible(box) || box->mode != OMNI_CYCLE)
            omnibox_open(box, OMNI_CYCLE, "");
        step(box, modifiers & GDK_SHIFT_MASK ? -1 : 1);
        return TRUE;
    }
    if (!omnibox_visible(box)) return FALSE;
    if (keyval == GDK_KEY_Escape) {
        cancel(NULL, box);
        return TRUE;
    }
    if (keyval == GDK_KEY_Up || keyval == GDK_KEY_Down) {
        step(box, keyval == GDK_KEY_Up ? -1 : 1);
        return TRUE;
    }
    if (keyval == GDK_KEY_Return || keyval == GDK_KEY_KP_Enter) {
        submitted(NULL, box);
        return TRUE;
    }
    return FALSE;
}

void omnibox_release(Omnibox *box, guint keyval) {
    if (omnibox_visible(box) && box->mode == OMNI_CYCLE &&
        (keyval == GDK_KEY_Control_L || keyval == GDK_KEY_Control_R))
        submitted(NULL, box);
}

void omnibox_init(Omnibox *box, GtkOverlay *parent, GKeyFile *state, OmniboxLookup lookup,
                  OmniboxCommit commit, gpointer user_data) {
    box->state = state;
    box->lookup = lookup;
    box->commit = commit;
    box->data = user_data;
    box->overlay = gtk_overlay_new();
    GtkWidget *backdrop = gtk_button_new();
    gtk_widget_set_focusable(backdrop, FALSE);
    gtk_widget_add_css_class(backdrop, "search-backdrop");
    g_signal_connect(backdrop, "clicked", G_CALLBACK(cancel), box);
    gtk_overlay_set_child(GTK_OVERLAY(box->overlay), backdrop);
    gtk_overlay_add_overlay(parent, box->overlay);
    gtk_widget_set_visible(box->overlay, FALSE);

    box->panel = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_widget_set_halign(box->panel, GTK_ALIGN_CENTER);
    gtk_widget_set_valign(box->panel, GTK_ALIGN_START);
    gtk_widget_set_margin_top(box->panel, 54);
    gtk_widget_set_focusable(box->panel, TRUE);
    gtk_widget_add_css_class(box->panel, "search-omnibox");
    gtk_overlay_add_overlay(GTK_OVERLAY(box->overlay), box->panel);

    box->entry = gtk_entry_new();
    gtk_entry_set_has_frame(GTK_ENTRY(box->entry), FALSE);
    gtk_box_append(GTK_BOX(box->panel), box->entry);
    box->scroll = gtk_scrolled_window_new();
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(box->scroll),
        GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_propagate_natural_height(GTK_SCROLLED_WINDOW(box->scroll), TRUE);
    box->list = gtk_list_box_new();
    gtk_list_box_set_selection_mode(GTK_LIST_BOX(box->list), GTK_SELECTION_SINGLE);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(box->scroll), box->list);
    gtk_box_append(GTK_BOX(box->panel), box->scroll);
    box->empty = gtk_label_new("No matching tabs");
    gtk_box_append(GTK_BOX(box->panel), box->empty);
    box->hint = gtk_label_new(NULL);
    gtk_widget_add_css_class(box->hint, "dim-label");
    gtk_widget_add_css_class(box->hint, "caption");
    gtk_box_append(GTK_BOX(box->panel), box->hint);
    g_signal_connect(box->list, "row-activated", G_CALLBACK(activated), box);
    g_signal_connect(box->entry, "changed", G_CALLBACK(changed), box);
    g_signal_connect(box->entry, "activate", G_CALLBACK(submitted), box);

    GdkDisplay *display = gtk_widget_get_display(GTK_WIDGET(parent));
    if (g_object_get_data(G_OBJECT(display), "search-omnibox-style")) return;
    g_object_set_data(G_OBJECT(display), "search-omnibox-style", GINT_TO_POINTER(1));
    GtkCssProvider *css = gtk_css_provider_new();
    gtk_css_provider_load_from_string(css,
        "button.search-backdrop { background: rgba(0,0,0,0.12); border: none; box-shadow: none; border-radius: 0; }"
        ".search-omnibox { background: @theme_bg_color; color: @theme_fg_color; padding: 12px;"
        "border-radius: 16px; box-shadow: 0 12px 42px rgba(0,0,0,0.22); }"
        ".search-omnibox entry { font-size: 1.2em; padding: 6px; }"
        ".search-omnibox list { background-color: transparent; }"
        ".search-omnibox row { padding: 8px 10px; border-radius: 8px; }"
        ".search-omnibox .caption { font-size: 0.9em; }");
    gtk_style_context_add_provider_for_display(display,
        GTK_STYLE_PROVIDER(css), GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    g_object_unref(css);
}
