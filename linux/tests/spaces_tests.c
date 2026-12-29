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

int main(int argc, char **argv) {
    g_test_init(&argc, &argv, NULL);
    g_test_add_func("/spaces/round-trip", space_round_trip);
    g_test_add_func("/spaces/invalid-ids", invalid_ids);
    return g_test_run();
}
