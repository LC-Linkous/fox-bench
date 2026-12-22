/* SPDX-License-Identifier: GPL-3.0-or-later
 * ble.h -- the ble kind on NimBLE (ble.c). */
#ifndef FOXBENCH_BLE_H
#define FOXBENCH_BLE_H
#include <stdbool.h>
#include <stdint.h>
#include "netcfg.h"
bool ble_init_once(void);                 /* start the host once; true when it is synced with the controller */
/* advertise as the fox: mac = the configured MAC (big-endian text order) when have_mac, name = the name on the air */
bool ble_up(const net_cfg_t *cfg, const uint8_t mac[6], bool have_mac, const char *name);
void ble_down(void);
bool ble_is_up(void);
bool ble_started(void);                   /* the host has been started (its RAM is taken until a restart) */
const char *ble_addr_text(void);          /* the static random address on the air, "C2:B0:..." */
bool ble_scan(void);                      /* passive 3 s scan, prints "-dBm name address" lines; the beacon pauses meanwhile */
#endif
