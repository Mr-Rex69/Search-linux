#include "link_preview.h"
#include "address.h"

WebKitWebView *link_preview_view(LinkPreview *preview) {
    if (!preview->overlay || !gtk_widget_get_visible(preview->overlay)) return NULL;
    GtkWidget *child = gtk_stack_get_visible_child(preview->stack);
    return child ? WEBKIT_WEB_VIEW(child) : NULL;
}

void link_preview_update(LinkPreview *preview, WebKitWebView *view) {
    if (!view || link_preview_view(preview) != view) return;
    const char *uri = webkit_web_view_get_uri(view);
    g_autofree char *site = address_site(uri);
    const char *title = webkit_web_view_get_title(view);
    gboolean private = webkit_network_session_is_ephemeral(webkit_web_view_get_network_session(view));
    g_autofree char *source = g_strconcat(private ? "Private · " : "", site ? site : "Preview", NULL);
    gtk_label_set_text(GTK_LABEL(preview->site), source);
    gtk_widget_set_tooltip_text(preview->site, uri);
    gtk_label_set_text(GTK_LABEL(preview->title), title ? title : "Link preview");
    gtk_widget_set_sensitive(preview->back, webkit_web_view_can_go_back(view));
    gtk_widget_set_sensitive(preview->forward, webkit_web_view_can_go_forward(view));
}

void link_preview_present(LinkPreview *preview, WebKitWebView *view) {
    if (!view) {
        gtk_widget_set_visible(preview->overlay, FALSE);
        return;
    }
    GtkWidget *canvas = gtk_widget_get_parent(preview->overlay);
    int x = CLAMP(gtk_widget_get_width(canvas) / 12, 8, 140);
    int y = CLAMP(gtk_widget_get_height(canvas) / 14, 8, 86);
    gtk_widget_set_margin_start(preview->panel, x);
    gtk_widget_set_margin_end(preview->panel, x);
    gtk_widget_set_margin_top(preview->panel, y);
    gtk_widget_set_margin_bottom(preview->panel, y);
    gtk_stack_set_visible_child(preview->stack, GTK_WIDGET(view));
    gtk_widget_set_visible(preview->overlay, TRUE);
    link_preview_update(preview, view);
    gtk_widget_grab_focus(GTK_WIDGET(view));
}

static void clicked(GtkButton *button, LinkPreview *preview) {
    WebKitWebView *view = link_preview_view(preview);
    if (!view) return;
    if (GTK_WIDGET(button) == preview->back) webkit_web_view_go_back(view);
    else if (GTK_WIDGET(button) == preview->forward) webkit_web_view_go_forward(view);
    else preview->action(preview->user_data, GTK_WIDGET(button) == preview->keep);
}

static GtkWidget *tool(LinkPreview *preview, GtkWidget *bar, const char *name, const char *tooltip) {
    GtkWidget *button = gtk_button_new_from_icon_name(name);
    gtk_widget_set_tooltip_text(button, tooltip);
    gtk_accessible_update_property(GTK_ACCESSIBLE(button), GTK_ACCESSIBLE_PROPERTY_LABEL, tooltip, -1);
    gtk_button_set_has_frame(GTK_BUTTON(button), FALSE);
    gtk_widget_set_valign(button, GTK_ALIGN_CENTER);
    g_signal_connect(button, "clicked", G_CALLBACK(clicked), preview);
    gtk_box_append(GTK_BOX(bar), button);
    return button;
}

static GtkWidget *caption(GtkWidget *labels, const char *style) {
    GtkWidget *label = gtk_label_new(NULL);
    gtk_label_set_single_line_mode(GTK_LABEL(label), TRUE);
    gtk_label_set_ellipsize(GTK_LABEL(label), PANGO_ELLIPSIZE_END);
    gtk_label_set_max_width_chars(GTK_LABEL(label), 48);
    gtk_widget_add_css_class(label, style);
    gtk_box_append(GTK_BOX(labels), label);
    return label;
}

void link_preview_init(LinkPreview *preview, GtkOverlay *canvas,
                       void (*action)(gpointer, gboolean), gpointer user_data) {
    preview->user_data = user_data;
    preview->action = action;
    preview->overlay = gtk_overlay_new();
    GtkWidget *backdrop = gtk_button_new();
    gtk_widget_add_css_class(backdrop, "preview-backdrop");
    gtk_widget_set_focusable(backdrop, FALSE);
    g_signal_connect(backdrop, "clicked", G_CALLBACK(clicked), preview);
    gtk_overlay_set_child(GTK_OVERLAY(preview->overlay), backdrop);
    preview->panel = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_add_css_class(preview->panel, "link-preview");
    gtk_widget_set_overflow(preview->panel, GTK_OVERFLOW_HIDDEN);
    gtk_overlay_add_overlay(GTK_OVERLAY(preview->overlay), preview->panel);
    GtkWidget *bar = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
    gtk_widget_set_margin_start(bar, 8);
    gtk_widget_set_margin_end(bar, 8);
    gtk_widget_set_margin_bottom(bar, 8);
    gtk_widget_set_margin_top(bar, 8);
    gtk_box_append(GTK_BOX(preview->panel), bar);
    preview->back = tool(preview, bar, "go-previous-symbolic", "Go back");
    preview->forward = tool(preview, bar, "go-next-symbolic", "Go forward");
    GtkWidget *labels = gtk_box_new(GTK_ORIENTATION_VERTICAL, 1);
    gtk_widget_set_hexpand(labels, TRUE);
    gtk_box_append(GTK_BOX(bar), labels);
    preview->title = caption(labels, "heading");
    preview->site = caption(labels, "dim-label");
    preview->keep = tool(preview, bar, "tab-new-symbolic", "Keep as tab (Ctrl+Enter)");
    preview->close = tool(preview, bar, "window-close-symbolic", "Close preview (Esc)");
    preview->stack = GTK_STACK(gtk_stack_new());
    gtk_stack_set_hhomogeneous(preview->stack, FALSE);
    gtk_stack_set_vhomogeneous(preview->stack, FALSE);
    gtk_widget_set_vexpand(GTK_WIDGET(preview->stack), TRUE);
    gtk_box_append(GTK_BOX(preview->panel), GTK_WIDGET(preview->stack));
    gtk_widget_set_visible(preview->overlay, FALSE);
    gtk_overlay_add_overlay(canvas, preview->overlay);
    GdkDisplay *display = gtk_widget_get_display(GTK_WIDGET(canvas));
    if (g_object_get_data(G_OBJECT(display), "search-link_preview-style")) return;
    g_object_set_data(G_OBJECT(display), "search-link_preview-style", GINT_TO_POINTER(1));
    g_autoptr(GtkCssProvider) css = gtk_css_provider_new();
    gtk_css_provider_load_from_string(css,
        "button.preview-backdrop { background: rgba(6,9,15,0.34); border: none; border-radius: 0; box-shadow: none; }"
        ".link-preview { background-color: @theme_bg_color; color: @theme_fg_color; border-radius: 16px;"
        "box-shadow: 0 10px 32px rgba(0,0,0,0.28); }"
        ".link-preview .dim-label { font-size: .9em; }");
    gtk_style_context_add_provider_for_display(display,
        GTK_STYLE_PROVIDER(css), GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
}
