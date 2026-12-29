#include "split_view.h"

static void split_pages(void) {
    GtkWidget *window = gtk_window_new();
    GtkWidget *stack = gtk_stack_new();
    gtk_window_set_child(GTK_WINDOW(window), stack);
    SplitView split = {0};
    split_view_init(&split, GTK_STACK(stack));
    GtkWidget *pages[5];
    for (int i = 0; i < 5; i++) {
        pages[i] = gtk_entry_new();
        gtk_stack_add_child(split.stack, pages[i]);
    }
    gtk_editable_set_text(GTK_EDITABLE(pages[1]), "unsaved input");
    g_assert_false(split_view_add(&split, pages[0], pages[0]));
    for (int i = 1; i < 4; i++) {
        g_assert_true(split_view_add(&split, pages[0], pages[i]));
        g_assert_cmpuint(split.count, ==, i + 1);
        g_assert_true(gtk_stack_get_visible_child(split.stack) == split.root);
    }
    g_assert_false(split_view_add(&split, pages[1], pages[4]));
    g_assert_false(split_view_add(&split, pages[1], pages[2]));
    g_assert_null(split_view_adjacent(&split, pages[0], -1));
    g_assert_true(split_view_adjacent(&split, pages[1], 1) == pages[2]);
    split_view_present(&split, pages[1]);
    g_assert_true(gtk_widget_has_css_class(split.frames[1], "focused"));
    split_view_present(&split, pages[4]);
    g_assert_true(gtk_stack_get_visible_child(split.stack) == pages[4]);
    split_view_present(&split, pages[2]);
    split_view_remove(&split, pages[2]);
    g_assert_cmpuint(split.count, ==, 3);
    g_assert_true(split_view_adjacent(&split, pages[1], 1) == pages[3]);
    split_view_separate(&split);
    g_assert_null(split.root);
    g_assert_cmpstr(gtk_editable_get_text(GTK_EDITABLE(pages[1])), ==, "unsaved input");
    g_assert_true(gtk_widget_get_parent(pages[1]) == stack);
    g_assert_true(split_view_add(&split, pages[0], pages[1]));
    split_view_remove(&split, pages[0]);
    g_assert_cmpuint(split.count, ==, 0);
    g_assert_true(gtk_widget_get_parent(pages[1]) == stack);
    gtk_window_destroy(GTK_WINDOW(window));
}

int main(int argc, char **argv) {
    g_test_init(&argc, &argv, NULL);
    if (!gtk_init_check()) {
        if (g_getenv("SEARCH_REQUIRE_TEST_DISPLAY")) g_error("GTK display unavailable");
        return 77;
    }
    g_test_add_func("/split/keep-pages", split_pages);
    return g_test_run();
}
