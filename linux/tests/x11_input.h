#pragma once

/* Exercise real WebKit hit testing and user activation only on CI's private
 * Xvfb server. These tests never send input during an ordinary local run. */
#ifdef SEARCH_X11_INPUT
G_GNUC_BEGIN_IGNORE_DEPRECATIONS
#include <gdk/x11/gdkx.h>
#include <X11/extensions/XTest.h>
#include <X11/keysym.h>

static void fixture_click(GtkWidget *widget, int x, int y, guint button, GdkModifierType mods) {
    g_assert_cmpstr(g_getenv("SEARCH_TEST_X11_INPUT"), ==, "1");
    GtkNative *root = gtk_widget_get_native(widget);
    GdkSurface *surface = gtk_native_get_surface(root);
    g_assert_true(GDK_IS_X11_SURFACE(surface));
    Display *display = gdk_x11_display_get_xdisplay(gdk_surface_get_display(surface));
    Window xid = gdk_x11_surface_get_xid(surface);
    graphene_point_t point = GRAPHENE_POINT_INIT(x, y), relative;
    g_assert_true(gtk_widget_compute_point(widget, GTK_WIDGET(root), &point, &relative));
    int scale = gdk_surface_get_scale_factor(surface);
    int sx, sy;
    Window child;
    g_assert_true(XTranslateCoordinates(display, xid, DefaultRootWindow(display),
        relative.x * scale, relative.y * scale, &sx, &sy, &child));
    XRaiseWindow(display, xid);
    XSetInputFocus(display, xid, RevertToParent, CurrentTime);
    XTestFakeMotionEvent(display, -1, sx, sy, CurrentTime);
    KeyCode ctrl = XKeysymToKeycode(display, XK_Control_L);
    KeyCode shift = XKeysymToKeycode(display, XK_Shift_L);
    if (mods & GDK_CONTROL_MASK) XTestFakeKeyEvent(display, ctrl, True, CurrentTime);
    if (mods & GDK_SHIFT_MASK) XTestFakeKeyEvent(display, shift, True, CurrentTime);
    XTestFakeButtonEvent(display, button, True, CurrentTime);
    XTestFakeButtonEvent(display, button, False, CurrentTime);
    if (mods & GDK_SHIFT_MASK) XTestFakeKeyEvent(display, shift, False, CurrentTime);
    if (mods & GDK_CONTROL_MASK) XTestFakeKeyEvent(display, ctrl, False, CurrentTime);
    XSync(display, False);
}
G_GNUC_END_IGNORE_DEPRECATIONS
#endif
