#include "spaces.h"

static void space_round_trip(void) {
    g_autoptr(GKeyFile) state = g_key_file_new();
    g_autoptr(Spaces) spaces = spaces_read(state);
    g_assert_cmpuint(spaces->items->len, ==, 1);
    g_assert_true(spaces->active->shared);
    Space *work = spaces_add(spaces, "Work", FALSE, NULL);
    g_assert_nonnull(work);
    g_assert_false(work->shared);
    g_assert_true(g_uuid_string_is_valid(work->id));
    g_assert_null(spaces_add(spaces, " work  ", FALSE, NULL));
    g_assert_true(spaces_edit(spaces, work, "Office", g_get_tmp_dir(), NULL));
    g_assert_false(spaces_edit(spaces, work, "Personal", NULL, NULL));
    g_assert_false(spaces_edit(spaces, work, "Lost", "relative", NULL));
    g_assert_false(spaces_move(spaces, work, 1));
    g_assert_true(spaces_move(spaces, work, -1));
    spaces->active = work;
    spaces_write(spaces, state);
    g_autoptr(Spaces) restored = spaces_read(state);
    g_assert_cmpuint(restored->items->len, ==, 2);
    g_assert_true(restored->active == g_ptr_array_index(restored->items, 0));
    g_assert_cmpstr(restored->active->name, ==, "Office");
    g_assert_cmpstr(restored->active->id, ==, work->id);
    g_assert_cmpstr(restored->active->download_dir, ==, g_get_tmp_dir());
    g_assert_false(restored->active->shared);
}

static void invalid_ids(void) {
    g_autoptr(GKeyFile) state = g_key_file_new();
    const char *ids[] = {"../../", "/tmp", "personal", "personal", "invalid"};
    g_key_file_set_string_list(state, "spaces", "order", ids, G_N_ELEMENTS(ids));
    g_key_file_set_string(state, "spaces", "active", "invalid");
    g_autoptr(Spaces) spaces = spaces_read(state);
    g_assert_cmpuint(spaces->items->len, ==, 1);
    g_assert_cmpstr(spaces->active->id, ==, PERSONAL_SPACE_ID);
}

static void removal(void) {
    g_autoptr(GKeyFile) state = g_key_file_new();
    g_autoptr(Spaces) spaces = spaces_read(state);
    Space *personal = spaces_home(spaces);
    g_assert_false(spaces_remove(spaces, personal, state));
    Space *work = spaces_add(spaces, "Work", FALSE, NULL);
    g_autofree char *id = g_strdup(work->id);
    g_autofree char *key = g_strconcat("space-", id, NULL);
    Space *school = spaces_add(spaces, "School", TRUE, NULL);
    spaces_write(spaces, state);
    g_assert_true(spaces_after_removal(spaces, personal) == work);
    g_assert_true(spaces_remove(spaces, personal, state));
    g_assert_false(g_key_file_has_group(state, "space-personal"));
    g_assert_false(g_key_file_has_group(state, "space-cleanup"));
    g_assert_true(spaces_home(spaces) == work);
    g_assert_true(spaces->active == work);
    g_assert_cmpuint(spaces->items->len, ==, 2);
    g_assert_true(spaces_move(spaces, school, -1));
    spaces_write(spaces, state);
    g_autoptr(Spaces) restored = spaces_read(state);
    g_assert_cmpuint(restored->items->len, ==, 2);
    g_assert_null(spaces_find(restored, PERSONAL_SPACE_ID));
    g_assert_cmpstr(spaces_home(restored)->id, ==, id);
    g_assert_false(spaces_home(restored)->shared);
    g_assert_true(space_route_set(state, "example.org", work));
    g_key_file_set_string(state, "settings", "external-space", id);
    g_assert_true(spaces_remove(spaces, work, state));
    g_assert_false(g_key_file_has_group(state, key));
    g_assert_true(g_key_file_get_boolean(state, "space-cleanup", id, NULL));
    g_assert_false(g_key_file_has_key(state, "settings", "external-space", NULL));
    g_assert_false(g_key_file_has_key(state, "space-routes", "example.org", NULL));
    g_assert_true(spaces->active == school);
    g_assert_false(spaces_remove(spaces, school, state));
}

static void route_names(void) {
    const char *input[][2] = {
        {"  https://www.Notion.so/page?x=1 ", "notion.so"},
        {"*.notion.so", "notion.so"}, {"docs.GOOGLE.com.", "docs.google.com"},
        {"localhost:3000", "localhost"}, {"www.com", "www.com"},
        {"bücher.de", "xn--bcher-kva.de"}, {"[::1]:9000", "::1"},
        {"", NULL}, {"file:///tmp/file", NULL}, {"a..b", NULL},
        {"bad label.test", NULL}, {"user@host.test", NULL}, {"word", NULL},
        {"https://", NULL}, {"-x.test", NULL}, {"ftp://x.test", NULL}
    };
    for (guint i = 0; i < G_N_ELEMENTS(input); i++) {
        g_autofree char *host = space_route_site(input[i][0]);
        g_assert_cmpstr(host, ==, input[i][1]);
    }
}

static void routing(void) {
    g_autoptr(GKeyFile) state = g_key_file_new();
    g_autoptr(Spaces) spaces = spaces_read(state);
    Space *home = spaces->active;
    Space *work = spaces_add(spaces, "Work", FALSE, NULL);
    g_assert_true(space_route_set(state, "*.example.org", home));
    g_assert_true(space_route_set(state, "docs.example.org", work));
    g_assert_true(space_route_set(state, "127.0.0.1", work));
    g_assert_true(space_route_set(state, "[::1]", home));
    g_assert_false(space_route_set(state, "file:///tmp/x", work));
    g_assert_null(space_route_target(spaces, state, "https://example.org", TRUE));
    g_key_file_set_boolean(state, "settings", "route-links", TRUE);
    g_assert_true(space_route_target(spaces, state, "https://www.example.org/", FALSE) == home);
    g_assert_true(space_route_target(spaces, state, "https://a.docs.example.org/", FALSE) == work);
    g_assert_true(space_route_target(spaces, state, "http://127.0.0.1:3333/x", FALSE) == work);
    g_assert_true(space_route_target(spaces, state, "http://[::1]/x", FALSE) == home);
    g_assert_null(space_route_target(spaces, state, "https://otherexample.org", FALSE));
    g_assert_null(space_route_target(spaces, state, "https://example.org.fake.test", FALSE));
    g_key_file_set_string(state, "settings", "external-space", work->id);
    g_assert_true(space_route_target(spaces, state, "https://another.example", TRUE) == work);
    g_assert_null(space_route_target(spaces, state, "file:///tmp/x", TRUE));
    g_assert_null(space_route_target(spaces, state, "https://another.example", FALSE));
    g_key_file_set_string(state, "space-routes", "docs.example.org", "unknown");
    g_assert_null(space_route_target(spaces, state, "https://docs.example.org", FALSE));
    space_routes_forget(state, work->id);
    g_assert_null(space_route_target(spaces, state, "https://another.example", TRUE));
    g_assert_null(space_route_target(spaces, state, "http://127.0.0.1", FALSE));
    g_assert_true(space_route_target(spaces, state, "http://example.org", FALSE) == home);
}

int main(int argc, char **argv) {
    g_test_init(&argc, &argv, NULL);
    g_test_add_func("/spaces/round-trip", space_round_trip);
    g_test_add_func("/spaces/invalid-ids", invalid_ids);
    g_test_add_func("/spaces/removal", removal);
    g_test_add_func("/spaces/route-names", route_names);
    g_test_add_func("/spaces/route-target", routing);
    return g_test_run();
}
