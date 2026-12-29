#include "home_tiles.h"
#include "bookmarks.h"

static void web_only(void) {
    g_autoptr(GKeyFile) state = g_key_file_new();
    const char *bad[] = {"file:///etc/hosts", "file:readme", "javascript:alert(1)", "data:text/plain,test",
        "my photos", "site:example.org", "about:blank", "https://name@example.com/", "who@site.invalid",
        "https://me:secret@example.org", "my-app:open", "https://", ""};
    for (guint i = 0; i < G_N_ELEMENTS(bad); i++)
        g_assert_false(home_tile_save(state, NULL, bad[i], "Name", NULL));
    g_assert_false(g_key_file_has_group(state, "bookmark-folders"));
    g_assert_true(home_tile_save(state, NULL, " localhost:8000 ", "  Hello \u202e   \n World! ", NULL));
    g_assert_true(home_tile_save(state, NULL, "example.org", "", NULL));
    g_assert_false(home_tile_save(state, NULL, "https://example.org", "Again", NULL));
    g_autoptr(GPtrArray) tiles = home_tiles_read(state);
    g_assert_cmpuint(tiles->len, ==, 2);
    HomeTile *local = g_ptr_array_index(tiles, 0);
    HomeTile *web = g_ptr_array_index(tiles, 1);
    g_assert_cmpstr(local->uri, ==, "http://localhost:8000");
    g_assert_cmpstr(local->name, ==, "Hello World!");
    g_assert_cmpstr(web->name, ==, "example.org");
    g_assert_cmpstr(web->uri, ==, "https://example.org");
}

static void folder(void) {
    g_autoptr(GKeyFile) state = g_key_file_new();
    const char *names[] = {"Bookmarks", "HoMe"};
    const char *items[] = {"https://one.org", "file:///tmp/doc", "https://two.org", "javascript:example"};
    const char *titles[] = {"One", "Local file", "Two"};
    g_autofree char *group = bookmark_group_name("HoMe");
    g_key_file_set_string_list(state, "bookmark-folders", "names", names, 2);
    g_key_file_set_string_list(state, group, "items", items, 4);
    g_key_file_set_string_list(state, group, "titles", titles, 3);
    g_assert_false(home_tile_move(state, items[0], -1));
    g_assert_true(home_tile_move(state, items[0], 1));
    g_assert_false(home_tile_remove(state, items[1]));
    g_assert_true(home_tile_save(state, items[0], "three.org", "Three", NULL));
    g_assert_false(home_tile_save(state, items[0], "four.org", "Four", NULL));
    g_autoptr(GPtrArray) tiles = home_tiles_read(state);
    g_assert_cmpuint(tiles->len, ==, 2);
    HomeTile *second = g_ptr_array_index(tiles, 1);
    g_assert_cmpstr(second->name, ==, "Three");
    g_assert_cmpstr(second->uri, ==, "https://three.org");
    g_assert_true(home_tile_remove(state, items[2]));
    g_auto(GStrv) remaining = g_key_file_get_string_list(state, group, "items", NULL, NULL);
    g_assert_cmpuint(g_strv_length(remaining), ==, 3);
    g_assert_cmpstr(remaining[0], ==, items[1]);
    g_assert_cmpstr(remaining[2], ==, items[3]);
}

static void limits(void) {
    g_autoptr(GKeyFile) state = g_key_file_new();
    g_autofree char *long_name = g_strnfill(200, 'a');
    for (int i = 0; i < HOME_TILE_LIMIT; i++) {
        g_autofree char *site = g_strdup_printf("example.org/%d", i);
        g_assert_true(home_tile_save(state, NULL, site, long_name, NULL));
    }
    g_assert_false(home_tile_save(state, NULL, "more.org", NULL, NULL));
    g_autoptr(GPtrArray) tiles = home_tiles_read(state);
    HomeTile *first = g_ptr_array_index(tiles, 0);
    g_assert_cmpint(g_utf8_strlen(first->name, -1), ==, HOME_TILE_NAME_LIMIT);
    g_assert_true(home_tile_save(state, first->source, "different.org", "New name", NULL));
    g_assert_cmpuint(tiles->len, ==, HOME_TILE_LIMIT);
}

int main(int argc, char **argv) {
    g_test_init(&argc, &argv, NULL);
    g_test_add_func("/tiles/web-only", web_only);
    g_test_add_func("/tiles/folder", folder);
    g_test_add_func("/tiles/limits", limits);
    return g_test_run();
}
