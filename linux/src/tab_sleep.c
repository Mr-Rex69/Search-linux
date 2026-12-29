#include "tab_sleep.h"

#define SLEEP_WORLD "org.searchlinux.Sleep"

gboolean tab_sleep_due(const TabSleep *sleep, gint64 now, guint pace) {
    static const guint minutes[] = {30, 10, 120, 0};
    guint wait = minutes[pace < G_N_ELEMENTS(minutes) ? pace : 0];
    return wait && !sleep->checking && !sleep->snapshot &&
        now - sleep->last_active >= wait * G_TIME_SPAN_MINUTE &&
        (!sleep->last_heard || now - sleep->last_heard >= 2 * G_TIME_SPAN_HOUR);
}

/* Only a flag crosses into the browser. Never copy an edited field. */
static void edited(WebKitUserContentManager *manager, JSCValue *message, WebKitWebView *view) {
    (void)manager;
    (void)message;
    g_object_set_data(G_OBJECT(view), "page-edited", GINT_TO_POINTER(TRUE));
}

void tab_sleep_watch(WebKitWebView *view) {
    WebKitUserContentManager *manager = webkit_web_view_get_user_content_manager(view);
    g_signal_connect_object(manager, "script-message-received::searchEdited",
                            G_CALLBACK(edited), view, 0);
    if (!webkit_user_content_manager_register_script_message_handler(manager,
        "searchEdited", SLEEP_WORLD)) return;
    g_object_set_data(G_OBJECT(view), "watching-edits", GINT_TO_POINTER(TRUE));
    /* Input in an embedded editor also protects its enclosing tab. */
    WebKitUserScript *watch = webkit_user_script_new_for_world(
        "(()=>{let sent=false;const mark=()=>{if(sent)return;sent=true;"
        "window.webkit.messageHandlers.searchEdited.postMessage(true)};"
        "for(const type of ['input','change','compositionstart','paste','drop'])"
        "addEventListener(type,mark,true)})();",
        WEBKIT_USER_CONTENT_INJECT_ALL_FRAMES, WEBKIT_USER_SCRIPT_INJECT_AT_DOCUMENT_START,
        SLEEP_WORLD, NULL, NULL);
    webkit_user_content_manager_add_script(manager, watch);
    webkit_user_script_unref(watch);
}

void tab_sleep_loaded(WebKitWebView *view, TabSleep *sleep, WebKitLoadEvent event) {
    if (event == WEBKIT_LOAD_COMMITTED) g_object_set_data(G_OBJECT(view), "page-edited", NULL);
    if (event != WEBKIT_LOAD_FINISHED || !sleep->restore_scroll) return;
    sleep->restore_scroll = FALSE;
    if (!sleep->scroll_x && !sleep->scroll_y) return;
    g_autofree char *scroll = g_strdup_printf("window.scrollTo(%d,%d)", sleep->scroll_x, sleep->scroll_y);
    webkit_web_view_evaluate_javascript(view, scroll, -1, SLEEP_WORLD, NULL, NULL, NULL, NULL);
}

gboolean tab_sleep_busy(WebKitWebView *view) {
    return !g_object_get_data(G_OBJECT(view), "watching-edits") ||
        g_object_get_data(G_OBJECT(view), "page-edited") ||
        webkit_web_view_is_loading(view) || webkit_web_view_is_playing_audio(view) ||
        webkit_web_view_get_camera_capture_state(view) != WEBKIT_MEDIA_CAPTURE_STATE_NONE ||
        webkit_web_view_get_microphone_capture_state(view) != WEBKIT_MEDIA_CAPTURE_STATE_NONE ||
        webkit_web_view_get_display_capture_state(view) != WEBKIT_MEDIA_CAPTURE_STATE_NONE;
}

typedef struct {
    SleepResult callback;
    gpointer data;
} Check;

static void checked(GObject *object, GAsyncResult *result, gpointer data) {
    Check *check = data;
    WebKitWebView *view = WEBKIT_WEB_VIEW(object);
    g_autoptr(JSCValue) answer = webkit_web_view_evaluate_javascript_finish(view, result, NULL);
    int x = 0, y = 0;
    gboolean safe = answer && jsc_value_is_array(answer);
    if (safe) {
        g_autoptr(JSCValue) left = jsc_value_object_get_property_at_index(answer, 0);
        g_autoptr(JSCValue) top = jsc_value_object_get_property_at_index(answer, 1);
        x = jsc_value_to_int32(left);
        y = jsc_value_to_int32(top);
    }
    check->callback(view, safe, x, y, check->data);
    g_free(check);
}

void tab_sleep_check(WebKitWebView *view, SleepResult result, gpointer data) {
    /* A page can change a form without firing an input event. Recheck the
     * document immediately before release, and keep it on any probe error. */
    static const char probe[] =
        "(()=>{if(document.pictureInPictureElement||document.fullscreenElement||window.opener)return null;"
        "for(const m of document.querySelectorAll('audio,video'))"
        "if(!m.paused&&!m.ended)return null;"
        "for(const e of document.querySelectorAll('input,textarea,option')){"
        "if(e.type==='hidden')continue;"
        "if(e.tagName==='OPTION'){if(e.selected!==e.defaultSelected&&e.defaultSelected)return null;continue}"
        "if(e.value!==e.defaultValue&&e.value!==''||"
        "((e.type==='checkbox'||e.type==='radio')&&e.checked!==e.defaultChecked))return null}"
        "return [scrollX,scrollY]})();";
    Check *check = g_new0(Check, 1);
    check->callback = result;
    check->data = data;
    webkit_web_view_evaluate_javascript(view, probe, -1, SLEEP_WORLD, NULL, NULL, checked, check);
}

gboolean tab_sleep_restore(WebKitWebView *view, TabSleep *sleep) {
    if (!sleep->snapshot) return FALSE;
    webkit_web_view_restore_session_state(view, sleep->snapshot);
    g_clear_pointer(&sleep->snapshot, webkit_web_view_session_state_unref);
    WebKitBackForwardList *history = webkit_web_view_get_back_forward_list(view);
    WebKitBackForwardListItem *current = webkit_back_forward_list_get_current_item(history);
    if (!current) return FALSE;
    sleep->restore_scroll = TRUE;
    webkit_web_view_go_to_back_forward_list_item(view, current);
    return TRUE;
}

void tab_sleep_clear(TabSleep *sleep) {
    g_clear_pointer(&sleep->snapshot, webkit_web_view_session_state_unref);
    sleep->restore_scroll = FALSE;
}
