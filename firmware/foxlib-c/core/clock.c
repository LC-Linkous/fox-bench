/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "clock.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static bool leap(int y) { return (y % 4 == 0 && y % 100 != 0) || y % 400 == 0; }
static int mdays(int y, int m) { static const int d[12] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 }; return m == 2 && leap(y) ? 29 : d[m - 1]; }
static bool num(const char *s, int n, int *out) { int v = 0; for (int i = 0; i < n; i++) { if (s[i] < '0' || s[i] > '9') return false; v = v * 10 + (s[i] - '0'); } *out = v; return true; }

bool clock_parse(const char *t, int64_t *secs) {
    int Y, M, D, h, m, s;
    if (!t || strlen(t) < 19 || t[4] != '-' || t[7] != '-' || (t[10] != 'T' && t[10] != ' ') || t[13] != ':' || t[16] != ':') return false;
    if (!num(t, 4, &Y) || !num(t + 5, 2, &M) || !num(t + 8, 2, &D) || !num(t + 11, 2, &h) || !num(t + 14, 2, &m) || !num(t + 17, 2, &s)) return false;
    if (Y < 2020 || Y > 2099 || M < 1 || M > 12 || D < 1 || D > mdays(Y, M) || h > 23 || m > 59 || s > 59) return false;
    int64_t days = 0;
    for (int y = 2000; y < Y; y++) days += leap(y) ? 366 : 365;
    for (int i = 1; i < M; i++) days += mdays(Y, i);
    days += D - 1;
    *secs = days * 86400 + h * 3600 + m * 60 + s;
    return true;
}
void clock_text(int64_t secs, char out[20]) {
    int64_t days = secs / 86400; int rem = (int)(secs % 86400);
    int Y = 2000; while (days >= (leap(Y) ? 366 : 365)) { days -= leap(Y) ? 366 : 365; Y++; }
    int M = 1; while (days >= mdays(Y, M)) { days -= mdays(Y, M); M++; }
    /* the ranges are bounded (clock_parse takes 2020-2099); the masks keep gcc's format-truncation check quiet */
    snprintf(out, 20, "%04u-%02u-%02uT%02u:%02u:%02u", (unsigned)Y % 10000, (unsigned)M % 100, (unsigned)(days + 1) % 100,
             (unsigned)(rem / 3600) % 100, (unsigned)(rem % 3600 / 60) % 100, (unsigned)(rem % 60) % 100);
}
