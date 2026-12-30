#include "tab_actions.h"

static void command_clicked(GtkButton *button, GtkWidget *page) {
    const TabActions *actions = g_object_get_data(G_OBJECT(button), "tab-actions");
    TabAction action = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(button), "tab-command"));
    GtkPopover *popover = GTK_POPOVER(gtk_widget_get_ancestor(GTK_WIDGET(button), GTK_TYPE_POPOVER));
    /* A command may immediately destroy the button the menu is anchored to. */
    gtk_popover_popdown(popover);
    actions->action(page, action);
}

static void popover_closed(GtkPopover *popover, gpointer data) {
    (void)data;
    gtk_widget_unparent(GTK_WIDGET(popover));
}

void tab_actions_popup(GtkWidget *anchor, GtkWidget *page, const TabActions *actions,
                       double x, double y) {
    gboolean pinned = g_object_get_data(G_OBJECT(page), "pinned") != NULL;
    gboolean private_tab = g_object_get_data(G_OBJECT(page), "private-tab") != NULL;
    gboolean awake = g_object_get_data(G_OBJECT(page), "keep-awake") != NULL;
    gboolean has_view = g_object_get_data(G_OBJECT(page), "content-manager") != NULL;
    gboolean muted = g_object_get_data(G_OBJECT(page), "muted") != NULL;
    const struct { const char *label; TabAction action; } commands[] = {
        { pinned ? "Unpin tab" : "Pin tab", TAB_PIN },
        { "Reload", TAB_RELOAD },
        { "Duplicate tab", TAB_DUPLICATE },
        { "Site information", TAB_INFO },
        { "Copy address", TAB_COPY_ADDRESS },
        { muted ? "Unmute tab" : "Mute tab", TAB_MUTE },
        { "Open in split view", TAB_SPLIT },
        { "Move to space…", TAB_MOVE },
        { has_view ? "Put tab to sleep" : "Wake tab", TAB_SLEEP },
        { awake ? "Allow automatic sleep" : "Keep tab awake", TAB_KEEP_AWAKE },
        { "Close tab", TAB_CLOSE },
        { "Close tabs below", TAB_CLOSE_BELOW },
        { "Close other tabs", TAB_CLOSE_OTHERS },
    };
    GtkWidget *popup = gtk_popover_new();
    gtk_popover_set_has_arrow(GTK_POPOVER(popup), FALSE);
    gtk_popover_set_position(GTK_POPOVER(popup), GTK_POS_BOTTOM);
    gtk_widget_set_parent(popup, anchor);
    GdkRectangle point = {(int)x, (int)y, 1, 1};
    gtk_popover_set_pointing_to(GTK_POPOVER(popup), &point);
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_popover_set_child(GTK_POPOVER(popup), box);
    for (guint i = 0; i < G_N_ELEMENTS(commands); i++) {
        if (private_tab && (commands[i].action == TAB_SLEEP || commands[i].action == TAB_KEEP_AWAKE))
            continue;
        if (commands[i].action == TAB_CLOSE)
            gtk_box_append(GTK_BOX(box), gtk_separator_new(GTK_ORIENTATION_HORIZONTAL));
        GtkWidget *item = gtk_button_new_with_label(commands[i].label);
        gtk_widget_add_css_class(item, "flat");
        gtk_label_set_xalign(GTK_LABEL(gtk_button_get_child(GTK_BUTTON(item))), 0);
        g_object_set_data(G_OBJECT(item), "tab-actions", (gpointer)actions);
        g_object_set_data(G_OBJECT(item), "tab-command", GINT_TO_POINTER(commands[i].action));
        g_signal_connect_object(item, "clicked", G_CALLBACK(command_clicked), page, 0);
        gtk_box_append(GTK_BOX(box), item);
    }
    g_signal_connect(popup, "closed", G_CALLBACK(popover_closed), NULL);
    gtk_popover_popup(GTK_POPOVER(popup));
}

static void clicked(GtkGestureClick *gesture, int presses, double x, double y, GtkWidget *page) {
    if (presses != 1) return;
    GtkWidget *anchor = gtk_event_controller_get_widget(GTK_EVENT_CONTROLLER(gesture));
    const TabActions *actions = g_object_get_data(G_OBJECT(anchor), "tab-actions");
    guint button = gtk_gesture_single_get_current_button(GTK_GESTURE_SINGLE(gesture));
    if (button == GDK_BUTTON_MIDDLE) {
        gtk_gesture_set_state(GTK_GESTURE(gesture), GTK_EVENT_SEQUENCE_CLAIMED);
        actions->action(page, TAB_CLOSE);
    } else if (button == GDK_BUTTON_SECONDARY) {
        gtk_gesture_set_state(GTK_GESTURE(gesture), GTK_EVENT_SEQUENCE_CLAIMED);
        tab_actions_popup(anchor, page, actions, x, y);
    }
}

static GdkContentProvider *prepare(GtkDragSource *source, double x, double y, GtkWidget *page) {
    (void)source;
    (void)x;
    (void)y;
    return gdk_content_provider_new_typed(GTK_TYPE_WIDGET, page);
}

static gboolean dropped(GtkDropTarget *target, const GValue *value,
                        double x, double y, gpointer data) {
    (void)x;
    (void)y;
    const TabActions *actions = data;
    GtkWidget *widget = gtk_event_controller_get_widget(GTK_EVENT_CONTROLLER(target));
    GtkWidget *page = g_value_get_object(value);
    if (!GTK_IS_WIDGET(page)) return FALSE;
    return actions->drop(page, g_object_get_data(G_OBJECT(widget), "drop-page"));
}

void tab_actions_drop_zone(GtkWidget *widget, const TabActions *actions) {
    GtkDropTarget *target = gtk_drop_target_new(GTK_TYPE_WIDGET, GDK_ACTION_MOVE);
    g_signal_connect(target, "drop", G_CALLBACK(dropped), (gpointer)actions);
    gtk_event_controller_set_propagation_phase(GTK_EVENT_CONTROLLER(target), GTK_PHASE_CAPTURE);
    gtk_widget_add_controller(widget, GTK_EVENT_CONTROLLER(target));
}

void tab_actions_attach(GtkWidget *label, GtkWidget *page, const TabActions *actions,
                        gboolean draggable) {
    g_object_set_data(G_OBJECT(label), "tab-actions", (gpointer)actions);
    GtkGesture *gesture = gtk_gesture_click_new();
    gtk_gesture_single_set_button(GTK_GESTURE_SINGLE(gesture), 0);
    gtk_event_controller_set_propagation_phase(GTK_EVENT_CONTROLLER(gesture), GTK_PHASE_CAPTURE);
    g_signal_connect_object(gesture, "pressed", G_CALLBACK(clicked), page, 0);
    gtk_widget_add_controller(label, GTK_EVENT_CONTROLLER(gesture));
    if (!draggable) return;
    GtkDragSource *source = gtk_drag_source_new();
    gtk_drag_source_set_actions(source, GDK_ACTION_MOVE);
    g_signal_connect_object(source, "prepare", G_CALLBACK(prepare), page, 0);
    gtk_widget_add_controller(label, GTK_EVENT_CONTROLLER(source));
    g_object_set_data(G_OBJECT(label), "drop-page", page);
    tab_actions_drop_zone(label, actions);
}
