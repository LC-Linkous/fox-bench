/* SPDX-License-Identifier: GPL-3.0-or-later
 * clock.h -- the board clock as the page and the CircuitPython foxes treat it: a civil date-time with no zone (the
 * page sends its own local wall time; the fox prints the same text back as clock= in its banner). The arithmetic is a
 * zone-less sum like netstealth.py's clock_seconds(), so the shell game's seat agrees across foxes and with the page. */
#ifndef FOXLIBC_CLOCK_H
#define FOXLIBC_CLOCK_H
#include <stdbool.h>
#include <stdint.h>
/* "YYYY-MM-DDTHH:MM:SS" (a trailing zone or anything after the seconds is ignored) -> seconds since 2000-01-01, or
 * false when it is not that shape or not a real date; years 2020-2099 */
bool clock_parse(const char *text, int64_t *secs_2000);
/* seconds since 2000-01-01 -> "YYYY-MM-DDTHH:MM:SS" (20 bytes) */
void clock_text(int64_t secs_2000, char out[20]);
/* seconds since 2000-01-01 of a Unix time, and back */
#define CLOCK_UNIX_2000 946684800LL
#endif
