#include "tab_sleep.h"

static void idle_times(void) {
    TabSleep sleep = {0};
    gint64 minute = G_TIME_SPAN_MINUTE;
    gint64 now = 1000 * minute;
    sleep.last_active = now - 9 * minute;
    g_assert_false(tab_sleep_due(&sleep, now, 1));
    sleep.last_active = now - 10 * minute;
    g_assert_true(tab_sleep_due(&sleep, now, 1));
    g_assert_false(tab_sleep_due(&sleep, now, 0));
    sleep.last_active = now - 30 * minute;
    g_assert_true(tab_sleep_due(&sleep, now, 0));
    g_assert_false(tab_sleep_due(&sleep, now, 2));
    sleep.last_active = now - 120 * minute;
    g_assert_true(tab_sleep_due(&sleep, now, 2));
    g_assert_false(tab_sleep_due(&sleep, now, 3));
    g_assert_true(tab_sleep_due(&sleep, now, 123));
    sleep.checking = TRUE;
    g_assert_false(tab_sleep_due(&sleep, now, 2));
}

static void recently_heard(void) {
    TabSleep sleep = {0};
    gint64 now = 5 * G_TIME_SPAN_HOUR;
    sleep.last_active = now - 3 * G_TIME_SPAN_HOUR;
    sleep.last_heard = now - G_TIME_SPAN_HOUR;
    g_assert_false(tab_sleep_due(&sleep, now, 0));
    g_assert_false(tab_sleep_due(&sleep, now, 1));
    g_assert_true(tab_sleep_due(&sleep, now + G_TIME_SPAN_HOUR, 0));
}

int main(int argc, char **argv) {
    g_test_init(&argc, &argv, NULL);
    g_test_add_func("/sleep/idle", idle_times);
    g_test_add_func("/sleep/recent-audio", recently_heard);
    return g_test_run();
}
