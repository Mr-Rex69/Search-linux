#include "site_card.h"
#include "address.h"

static void prepare_card(GtkWidget *widget, SiteCard *card) {
    (void)widget;
    card->prepare(card->data);
}

static void invoke(GtkWidget *widget, SiteCard *card) {
    if (card->filling) return;
    SiteCommand action = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(widget), "site-command"));
    if (action == SITE_OPEN || action == SITE_PRINT || action == SITE_RELOAD ||
        action == SITE_HIDE || action == SITE_COPY)
        gtk_popover_popdown(GTK_POPOVER(card->popover));
    card->command(card->data, action);
}

static void bind_action(SiteCard *card, GtkWidget *widget, const char *signal, SiteCommand action) {
    g_object_set_data(G_OBJECT(widget), "site-command", GINT_TO_POINTER(action));
    g_signal_connect(widget, signal, G_CALLBACK(invoke), card);
}

static GtkWidget *icon_button(SiteCard *card, const char *icon, const char *label, SiteCommand action) {
    GtkWidget *button = gtk_button_new_from_icon_name(icon);
    gtk_widget_set_tooltip_text(button, label);
    gtk_widget_add_css_class(button, "flat");
    bind_action(card, button, "clicked", action);
    return button;
}

static GtkWidget *label_new(void) {
    GtkWidget *label = gtk_label_new(NULL);
    gtk_label_set_xalign(GTK_LABEL(label), 0);
    gtk_label_set_ellipsize(GTK_LABEL(label), PANGO_ELLIPSIZE_END);
    gtk_label_set_max_width_chars(GTK_LABEL(label), 42);
    return label;
}

static GtkWidget *setting(SiteCard *card, const char *label, SiteCommand action) {
    GtkWidget *check = gtk_check_button_new_with_label(label);
    bind_action(card, check, "toggled", action);
    gtk_box_append(GTK_BOX(card->actions), check);
    return check;
}

void site_card_init(SiteCard *card, void (*prepare)(gpointer),
                    void (*command)(gpointer, SiteCommand), gpointer data) {
    card->data = data;
    card->command = command;
    card->prepare = prepare;
    card->button = gtk_menu_button_new();
    gtk_menu_button_set_icon_name(GTK_MENU_BUTTON(card->button), "dialog-information-symbolic");
    gtk_menu_button_set_has_frame(GTK_MENU_BUTTON(card->button), FALSE);
    gtk_widget_set_tooltip_text(card->button, "Site information (Ctrl+I)");
    card->popover = gtk_popover_new();
    gtk_menu_button_set_popover(GTK_MENU_BUTTON(card->button), card->popover);
    g_signal_connect(card->popover, "show", G_CALLBACK(prepare_card), card);

    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_widget_set_margin_top(box, 6);
    gtk_widget_set_margin_bottom(box, 6);
    gtk_widget_set_margin_start(box, 6);
    gtk_widget_set_margin_end(box, 6);
    gtk_widget_set_size_request(box, 310, -1);
    gtk_popover_set_child(GTK_POPOVER(card->popover), box);
    card->title = label_new();
    gtk_widget_add_css_class(card->title, "heading");
    gtk_box_append(GTK_BOX(box), card->title);
    GtkWidget *address = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
    card->entry = gtk_entry_new();
    gtk_entry_set_placeholder_text(GTK_ENTRY(card->entry), "Search or enter address");
    bind_action(card, card->entry, "activate", SITE_OPEN);
    gtk_widget_set_hexpand(card->entry, TRUE);
    gtk_box_append(GTK_BOX(address), card->entry);
    gtk_box_append(GTK_BOX(address), icon_button(card, "edit-copy-symbolic", "Copy address", SITE_COPY));
    gtk_box_append(GTK_BOX(box), address);
    card->connection = label_new();
    gtk_box_append(GTK_BOX(box), card->connection);
    card->scope = label_new();
    gtk_widget_add_css_class(card->scope, "dim-label");
    gtk_box_append(GTK_BOX(box), card->scope);
    gtk_box_append(GTK_BOX(box), gtk_separator_new(GTK_ORIENTATION_HORIZONTAL));

    GtkWidget *tools = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
    gtk_box_append(GTK_BOX(tools), icon_button(card, "zoom-out-symbolic", "Zoom out", SITE_ZOOM_OUT));
    card->zoom = gtk_button_new_with_label("100%");
    gtk_widget_set_tooltip_text(card->zoom, "Reset zoom");
    gtk_widget_set_hexpand(card->zoom, TRUE);
    bind_action(card, card->zoom, "clicked", SITE_ZOOM_RESET);
    gtk_box_append(GTK_BOX(tools), card->zoom);
    gtk_box_append(GTK_BOX(tools), icon_button(card, "zoom-in-symbolic", "Zoom in", SITE_ZOOM_IN));
    gtk_box_append(GTK_BOX(tools), icon_button(card, "document-print-symbolic", "Print page", SITE_PRINT));
    gtk_box_append(GTK_BOX(tools), icon_button(card, "view-refresh-symbolic", "Reload", SITE_RELOAD));
    gtk_box_append(GTK_BOX(box), tools);
    card->actions = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    gtk_box_append(GTK_BOX(box), card->actions);
    card->block = setting(card, "Block ads and trackers", SITE_BLOCK);
    card->autoplay = setting(card, "Allow automatic media playback", SITE_AUTOPLAY);
    card->awake = setting(card, "Keep this site awake", SITE_AWAKE);
    GtkWidget *hide = gtk_button_new_with_label("Hide elements on this site…");
    bind_action(card, hide, "clicked", SITE_HIDE);
    gtk_box_append(GTK_BOX(card->actions), hide);
}

void site_card_zoom(SiteCard *card, double level) {
    g_autofree char *label = g_strdup_printf("%.0f%%", level * 100);
    gtk_button_set_label(GTK_BUTTON(card->zoom), label);
}

void site_card_update(SiteCard *card, WebKitWebView *view, int tab_id,
                      const char *uri, const char *scope, gboolean blocked,
                      gboolean autoplay, gboolean awake) {
    card->filling = TRUE;
    card->tab_id = tab_id;
    g_autofree char *site = address_site(uri);
    gboolean blank = g_str_equal(uri, "about:blank");
    gtk_label_set_text(GTK_LABEL(card->title), site ? site : blank ? "New tab" : "Page information");
    gtk_editable_set_text(GTK_EDITABLE(card->entry), blank ? "" : uri);
    gtk_editable_set_position(GTK_EDITABLE(card->entry), 0);
    const char *connection = g_str_has_prefix(uri, "file:") ? "Local file" : "Browser page";
    if (address_is_web(uri)) {
        GTlsCertificate *certificate = NULL;
        GTlsCertificateFlags errors = 0;
        if (g_ascii_strncasecmp(uri, "https:", 6)) connection = "HTTP · Unencrypted connection";
        else if (webkit_web_view_get_tls_info(view, &certificate, &errors) && certificate && !errors)
            connection = "HTTPS · Encrypted connection";
        else connection = "HTTPS · Certificate details unavailable";
    }
    gtk_label_set_text(GTK_LABEL(card->connection), connection);
    gtk_label_set_text(GTK_LABEL(card->scope), scope);
    site_card_zoom(card, webkit_web_view_get_zoom_level(view));
    gtk_widget_set_visible(card->actions, site != NULL);
    gtk_check_button_set_active(GTK_CHECK_BUTTON(card->block), blocked);
    gtk_check_button_set_active(GTK_CHECK_BUTTON(card->autoplay), autoplay);
    gtk_check_button_set_active(GTK_CHECK_BUTTON(card->awake), awake);
    card->filling = FALSE;
}
