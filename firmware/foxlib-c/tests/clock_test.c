/* SPDX-License-Identifier: GPL-3.0-or-later
 * clock_test.c -- core/clock.c against values from Python's datetime (seconds since 2000-01-01, zone-less), both
 * ways, and the shapes it must refuse. */
#include "clock.h"
#include <stdio.h>
#include <string.h>
static int fails;
static void ok(int c, const char *what) { if (!c) { printf("FAIL %s\n", what); fails++; } }
int main(void) {
    static const struct { const char *t; long long s; } v[] = {
        { "2026-12-22T00:12:34", 851213554LL }, { "2024-02-29T23:59:59", 762566399LL }, { "2020-01-01T00:00:00", 631152000LL },
        { "2099-12-31T23:59:59", 3155759999LL }, { "2028-03-01T00:00:00", 888796800LL } };
    for (unsigned i = 0; i < sizeof v / sizeof v[0]; i++) {
        int64_t s = -1; char out[20];
        ok(clock_parse(v[i].t, &s) && s == v[i].s, v[i].t);
        clock_text(v[i].s, out); ok(!strcmp(out, v[i].t), out);
    }
    int64_t s;
    ok(clock_parse("2026-12-22T00:12:34-05:00", &s) && s == 851213554LL, "zone suffix ignored");
    ok(clock_parse("2026-12-22 00:12:34", &s), "space separator");
    ok(!clock_parse("2019-12-31T23:59:59", &s), "before 2020");
    ok(!clock_parse("2026-02-29T00:00:00", &s), "not a leap year");
    ok(!clock_parse("2026-13-01T00:00:00", &s), "month 13");
    ok(!clock_parse("2026-12-22T24:00:00", &s), "hour 24");
    ok(!clock_parse("now", &s) && !clock_parse("", &s) && !clock_parse("1734825154", &s), "not a date");
    printf("clock: %d checks, %d failed\n", 10 + 7, fails);
    return fails ? 1 : 0;
}
