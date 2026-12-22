/* SPDX-License-Identifier: GPL-3.0-or-later
 * serve.h -- the checkpoint section on the ESP32: portal, captive DNS, finds.csv / near.csv (serve.c). */
#ifndef FOXBENCH_SERVE_H
#define FOXBENCH_SERVE_H
#include <stdbool.h>
#include "ble.h"
#include "netcfg.h"
void serve_init(const net_cfg_t *cfg, const char *uid);          /* after a (re)load */
bool serve_portal_open(int cycle);                               /* on an access-point wake */
void serve_portal_close(void);
bool serve_portal_is_open(void);
void serve_tick(int cycle, bool log_finds);                      /* from the fox's poll while up */
bool serve_find(int cycle, const char *callsign, const char *via);
bool serve_near(int cycle, const char *kind, const char *key, int rssi, bool have_rssi, const char *name);   /* key = an address, kept in RAM only */
unsigned serve_hits(void);
#endif
