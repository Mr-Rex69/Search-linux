#include "links.h"
#include "address.h"

typedef struct {
    LinkOpen open;
} Handlers;

typedef struct {
    GWeakRef view;
    char *uri;
    LinkTarget target;
} LinkAction;

LinkTarget link_target(guint button, GdkModifierType modifiers) {
    if (button != GDK_BUTTON_PRIMARY && button != GDK_BUTTON_MIDDLE) return LINK_DEFAULT;
    if (modifiers & (GDK_ALT_MASK | GDK_SUPER_MASK | GDK_META_MASK)) return LINK_DEFAULT;
    if (modifiers & GDK_SHIFT_MASK)
        return button == GDK_BUTTON_MIDDLE || (modifiers & GDK_CONTROL_MASK) ? LINK_FOREGROUND : LINK_SHIFT;
    if (button == GDK_BUTTON_MIDDLE || (modifiers & GDK_CONTROL_MASK)) return LINK_BACKGROUND;
    return LINK_DEFAULT;
}

gboolean link_behind(WebKitNavigationAction *action) {
    guint button = webkit_navigation_action_get_mouse_button(action);
    GdkModifierType modifiers = webkit_navigation_action_get_modifiers(action);
    return !(modifiers & GDK_SHIFT_MASK) &&
           (button == GDK_BUTTON_MIDDLE || (modifiers & GDK_CONTROL_MASK));
}

static gboolean navigate_link(WebKitWebView *view, WebKitPolicyDecision *decision,
                              WebKitPolicyDecisionType type, Handlers *handlers) {
    if (type != WEBKIT_POLICY_DECISION_TYPE_NAVIGATION_ACTION &&
        type != WEBKIT_POLICY_DECISION_TYPE_NEW_WINDOW_ACTION) return FALSE;
    WebKitNavigationAction *action = webkit_navigation_policy_decision_get_navigation_action(
        WEBKIT_NAVIGATION_POLICY_DECISION(decision));
    if (webkit_navigation_action_get_navigation_type(action) != WEBKIT_NAVIGATION_TYPE_LINK_CLICKED ||
        !webkit_navigation_action_is_user_gesture(action)) return FALSE;
    LinkTarget target = link_target(webkit_navigation_action_get_mouse_button(action),
                                    webkit_navigation_action_get_modifiers(action));
    if (target == LINK_DEFAULT && type == WEBKIT_POLICY_DECISION_TYPE_NEW_WINDOW_ACTION)
        target = LINK_NEW_WINDOW;
    if (target == LINK_DEFAULT) return FALSE;
    const char *url = webkit_uri_request_get_uri(webkit_navigation_action_get_request(action));
    if (!address_is_web(url) || !handlers->open(view, url, target)) return FALSE;
    webkit_policy_decision_ignore(decision);
    return TRUE;
}

static void release_link(gpointer data) {
    LinkAction *action = data;
    g_weak_ref_clear(&action->view);
    g_free(action->uri);
    g_free(action);
}

static void activate_link(GSimpleAction *action, GVariant *parameter, LinkAction *link) {
    (void)action;
    (void)parameter;
    g_autoptr(WebKitWebView) view = g_weak_ref_get(&link->view);
    if (!view) return;
    Handlers *handlers = g_object_get_data(G_OBJECT(view), "search-links");
    if (handlers) handlers->open(view, link->uri, link->target);
}

static gboolean menu(WebKitWebView *view, WebKitContextMenu *menu,
                     WebKitHitTestResult *hit, gpointer data) {
    (void)data;
    const char *uri = webkit_hit_test_result_get_link_uri(hit);
    if (!address_is_web(uri)) return FALSE;
    const struct { const char *name, *title; LinkTarget target; } items[] = {
        {"link-in-tab", "Open Link in New Tab", LINK_BACKGROUND},
        {"link-in-private-tab", "Open Link in Private Tab", LINK_PRIVATE},
        {"preview-link", "Preview Link", LINK_PREVIEW},
        {"link-in-split", "Open Link in Split View", LINK_SPLIT},
    };
    for (guint i = 0; i < G_N_ELEMENTS(items); i++) {
        g_autoptr(GSimpleAction) action = g_simple_action_new(items[i].name, NULL);
        LinkAction *link = g_new0(LinkAction, 1);
        g_weak_ref_init(&link->view, view);
        link->uri = g_strdup(uri);
        link->target = items[i].target;
        g_object_set_data_full(G_OBJECT(action), "link", link, release_link);
        g_signal_connect(action, "activate", G_CALLBACK(activate_link), link);
        WebKitContextMenuItem *item = webkit_context_menu_item_new_from_gaction(
            G_ACTION(action), items[i].title, NULL);
        webkit_context_menu_insert(menu, item, i);
    }
    webkit_context_menu_insert(menu, webkit_context_menu_item_new_separator(), G_N_ELEMENTS(items));
    return FALSE;
}

void links_attach(WebKitWebView *view, LinkOpen open) {
    Handlers *handlers = g_new0(Handlers, 1);
    handlers->open = open;
    g_object_set_data_full(G_OBJECT(view), "search-links", handlers, g_free);
    g_signal_connect(view, "decide-policy", G_CALLBACK(navigate_link), handlers);
    g_signal_connect(view, "context-menu", G_CALLBACK(menu), NULL);
}
