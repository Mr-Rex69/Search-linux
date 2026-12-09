#include "passwords.h"

#include <string.h>

static void test_password_generation_length_and_charset(void) {
    GError *error = NULL;
    char *password = passwords_generate(32, &error);
    g_assert_no_error(error);
    g_assert_nonnull(password);
    g_assert_cmpuint(strlen(password), ==, 32);
    const char *alphabet =
        "ABCDEFGHJKLMNPQRSTUVWXYZabcdefghijkmnopqrstuvwxyz23456789!@#$%^&*()-_=+";
    for (const char *p = password; *p; p++)
        g_assert_nonnull(strchr(alphabet, *p));
    g_free(password);
}

static void test_password_generation_rejects_weak_lengths(void) {
    GError *error = NULL;
    char *password = passwords_generate(8, &error);
    g_assert_null(password);
    g_assert_error(error, G_FILE_ERROR, G_FILE_ERROR_INVAL);
    g_clear_error(&error);

    password = passwords_generate(129, &error);
    g_assert_null(password);
    g_assert_error(error, G_FILE_ERROR, G_FILE_ERROR_INVAL);
    g_clear_error(&error);
}

int main(int argc, char **argv) {
    g_test_init(&argc, &argv, NULL);
    g_test_add_func("/passwords/generate-length-charset",
                    test_password_generation_length_and_charset);
    g_test_add_func("/passwords/reject-invalid-length",
                    test_password_generation_rejects_weak_lengths);
    return g_test_run();
}
