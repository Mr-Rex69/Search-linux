#include "curtain.h"
#include "element_rules.h"
#include "address.h"

#include <string.h>

/* Keep a reference to just this sheet. The view can also hold rules from
 * extensions and the built-in blocker. */
void curtain_apply(WebKitWebView *view, GKeyFile *state, const char *group, const char *uri) {
    WebKitUserContentManager *manager = webkit_web_view_get_user_content_manager(view);
    WebKitUserStyleSheet *old = g_object_get_data(G_OBJECT(manager), "site-curtain");
    if (old) {
        webkit_user_content_manager_remove_style_sheet(manager, old);
        g_object_set_data(G_OBJECT(manager), "site-curtain", NULL);
    }
    if (!group) return;
    g_autofree char *css = element_rules_css(state, group);
    if (!css) return;
    g_autoptr(GUri) parsed = g_uri_parse(uri, G_URI_FLAGS_ENCODED, NULL);
    if (!parsed || !g_uri_get_host(parsed)) return;
    const char *host = g_uri_get_host(parsed);
    g_autofree char *match = strchr(host, ':') ? g_strdup_printf("*://[%s]/*", host)
                                               : g_strdup_printf("*://%s/*", host);
    const char *allow[] = {match, NULL};
    WebKitUserStyleSheet *sheet = webkit_user_style_sheet_new(css,
        WEBKIT_USER_CONTENT_INJECT_TOP_FRAME, WEBKIT_USER_STYLE_LEVEL_USER, allow, NULL);
    webkit_user_content_manager_add_style_sheet(manager, sheet);
    g_object_set_data_full(G_OBJECT(manager), "site-curtain", sheet,
                           (GDestroyNotify)webkit_user_style_sheet_unref);
}

typedef struct {
    CurtainResult report;
    char *group;
} Request;

static void picked(GObject *object, GAsyncResult *result, gpointer data) {
    Request *request = data;
    WebKitWebView *view = WEBKIT_WEB_VIEW(object);
    g_autoptr(JSCValue) value = webkit_web_view_call_async_javascript_function_finish(view, result, NULL);
    if (g_object_get_data(object, "curtain-request") == request) {
        g_object_set_data(object, "curtain-request", NULL);
        g_autofree char *selector = value && jsc_value_is_string(value) ? jsc_value_to_string(value) : NULL;
        request->report(view, request->group, selector && *selector ? CURTAIN_ADD : CURTAIN_CANCEL, selector);
    }
    g_free(request->group);
    g_free(request);
}

gboolean curtain_cancel(WebKitWebView *view) {
    if (!view || !g_object_get_data(G_OBJECT(view), "curtain-request")) return FALSE;
    g_object_set_data(G_OBJECT(view), "curtain-request", NULL);
    webkit_web_view_evaluate_javascript(view, "globalThis.searchPicker?.cancel()", -1,
        CURTAIN_WORLD, NULL, NULL, NULL, NULL);
    return TRUE;
}

static void run_picker(WebKitWebView *view, const char *group, CurtainResult report,
                       const char *code, gssize length, GVariant *arguments) {
    curtain_cancel(view);
    Request *request = g_new0(Request, 1);
    request->report = report;
    request->group = g_strdup(group);
    g_object_set_data(G_OBJECT(view), "curtain-request", request);
    webkit_web_view_call_async_javascript_function(view, code, length, arguments, CURTAIN_WORLD,
                                                    NULL, NULL, picked, request);
}

void curtain_pick(WebKitWebView *view, const char *group, CurtainResult report) {
    g_autoptr(GBytes) bytes = g_resources_lookup_data("/com/mrrex/SearchLinux/element-picker.js",
                                                      G_RESOURCE_LOOKUP_FLAGS_NONE, NULL);
    if (!bytes) {
        report(view, group, CURTAIN_CANCEL, NULL);
        return;
    }
    gsize length;
    const char *code = g_bytes_get_data(bytes, &length);
    gtk_widget_grab_focus(GTK_WIDGET(view));
    run_picker(view, group, report, code, length, NULL);
}

typedef struct {
    WebKitWebView *view;
    char *group;
    CurtainResult report;
    GtkWindow *window;
    GtkWidget *entry;
    GtkWidget *error;
} Manager;

static void manager_free(gpointer data) {
    Manager *manager = data;
    if (manager->view)
        g_object_remove_weak_pointer(G_OBJECT(manager->view), (gpointer *)&manager->view);
    g_free(manager->group);
    g_free(manager);
}

static void restore_rule(GtkButton *button, Manager *manager) {
    const char *selector = g_object_get_data(G_OBJECT(button), "selector");
    if (manager->view) manager->report(manager->view, manager->group, CURTAIN_RESTORE, selector);
    gtk_window_destroy(manager->window);
}

static void manual_hide(GtkButton *button, Manager *manager) {
    (void)button;
    if (!manager->view) return;
    g_autofree char *selector = g_strdup(gtk_editable_get_text(GTK_EDITABLE(manager->entry)));
    g_strstrip(selector);
    if (!element_selector_safe(selector)) {
        gtk_label_set_text(GTK_LABEL(manager->error), "Enter a CSS selector of up to 512 characters.");
        return;
    }
    GVariantDict args;
    g_variant_dict_init(&args, NULL);
    g_variant_dict_insert(&args, "selector", "s", selector);
    g_autoptr(GVariant) arguments = g_variant_ref_sink(g_variant_dict_end(&args));
    run_picker(manager->view, manager->group, manager->report,
        "try{const el=document.querySelector(selector);"
        "return el && el!==document.body && el!==document.documentElement ? selector : ''}"
        "catch{return ''}", -1, arguments);
    gtk_window_destroy(manager->window);
}

static void pick_clicked(GtkButton *button, Manager *manager) {
    (void)button;
    if (manager->view) manager->report(manager->view, manager->group, CURTAIN_PICK, NULL);
    gtk_window_destroy(manager->window);
}

void curtain_manage(WebKitWebView *view, GtkWindow *parent, GKeyFile *state,
                    const char *group, CurtainResult report) {
    Manager *manager = g_new0(Manager, 1);
    manager->view = view;
    manager->group = g_strdup(group);
    manager->report = report;
    g_object_add_weak_pointer(G_OBJECT(view), (gpointer *)&manager->view);
    GtkWindow *window = GTK_WINDOW(gtk_window_new());
    manager->window = window;
    g_object_set_data_full(G_OBJECT(window), "curtain", manager, manager_free);
    g_autofree char *site = address_site(webkit_web_view_get_uri(view));
    g_autofree char *title = g_strdup_printf("Hidden elements · %s", site ? site : "");
    gtk_window_set_title(window, title);
    gtk_window_set_default_size(window, 480, 340);
    gtk_window_set_transient_for(window, parent);
    gtk_window_set_modal(window, TRUE);
    gtk_window_set_destroy_with_parent(window, TRUE);
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 10);
    gtk_widget_set_margin_top(box, 16);
    gtk_widget_set_margin_bottom(box, 16);
    gtk_widget_set_margin_start(box, 18);
    gtk_widget_set_margin_end(box, 18);
    gtk_window_set_child(window, box);
    GtkWidget *pick = gtk_button_new_with_label("Choose an element on the page");
    gtk_widget_add_css_class(pick, "suggested-action");
    g_signal_connect(pick, "clicked", G_CALLBACK(pick_clicked), manager);
    gtk_box_append(GTK_BOX(box), pick);
    GtkWidget *manual = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    manager->entry = gtk_entry_new();
    gtk_entry_set_placeholder_text(GTK_ENTRY(manager->entry), "CSS selector, e.g. .newsletter");
    gtk_entry_set_activates_default(GTK_ENTRY(manager->entry), TRUE);
    gtk_widget_set_hexpand(manager->entry, TRUE);
    GtkWidget *hide = gtk_button_new_with_label("Hide");
    g_signal_connect(hide, "clicked", G_CALLBACK(manual_hide), manager);
    gtk_window_set_default_widget(window, hide);
    gtk_box_append(GTK_BOX(manual), manager->entry);
    gtk_box_append(GTK_BOX(manual), hide);
    gtk_box_append(GTK_BOX(box), manual);
    manager->error = gtk_label_new("");
    gtk_widget_add_css_class(manager->error, "error");
    gtk_box_append(GTK_BOX(box), manager->error);
    GtkWidget *scroll = gtk_scrolled_window_new();
    gtk_widget_set_vexpand(scroll, TRUE);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroll), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    GtkWidget *list = gtk_box_new(GTK_ORIENTATION_VERTICAL, 5);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll), list);
    gtk_box_append(GTK_BOX(box), scroll);
    g_auto(GStrv) rules = element_rules_read(state, group);
    if (!rules[0]) gtk_box_append(GTK_BOX(list), gtk_label_new("No hidden elements on this site"));
    for (int i = (int)g_strv_length(rules) - 1; i >= 0; i--) {
        GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
        GtkWidget *name = gtk_label_new(rules[i]);
        gtk_widget_set_tooltip_text(name, rules[i]);
        gtk_label_set_xalign(GTK_LABEL(name), 0);
        gtk_label_set_ellipsize(GTK_LABEL(name), PANGO_ELLIPSIZE_MIDDLE);
        gtk_widget_set_hexpand(name, TRUE);
        gtk_box_append(GTK_BOX(row), name);
        GtkWidget *restore = gtk_button_new_with_label("Restore");
        g_object_set_data_full(G_OBJECT(restore), "selector", g_strdup(rules[i]), g_free);
        g_signal_connect(restore, "clicked", G_CALLBACK(restore_rule), manager);
        gtk_box_append(GTK_BOX(row), restore);
        gtk_box_append(GTK_BOX(list), row);
    }
    GtkWidget *all = gtk_button_new_with_label("Restore all on this site");
    gtk_widget_set_sensitive(all, rules[0] != NULL);
    g_signal_connect(all, "clicked", G_CALLBACK(restore_rule), manager);
    gtk_box_append(GTK_BOX(box), all);
    gtk_window_present(window);
}
