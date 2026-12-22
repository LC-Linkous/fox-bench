/* SPDX-License-Identifier: GPL-3.0-or-later
 * ble.h -- the ble kind on NimBLE (ble.c). */
#ifndef FOXBENCH_BLE_H
#define FOXBENCH_BLE_H
#include <stdbool.h>
#include <stdint.h>
#include "netcfg.h"
bool ble_init_once(void);                 /* start the host once; true when it is synced with the controller */
/* advertise as the fox: mac = the MAC (big-endian text order) when have_mac, name = the name on the air (scan
 * response), adv = the advertising data (<= 31 bytes), power in dBm (the chip's 3 dB steps) */
bool ble_up(const net_cfg_t *cfg, const uint8_t mac[6], bool have_mac, const char *name, const uint8_t *adv, int adv_len, double power_dbm);
bool ble_set_adv(const uint8_t *adv, int len);   /* swap the advertising data (payload interleave); restarts the advertisement when up */
void ble_set_power(double dbm);                   /* a new power; restarts the advertisement when up */
void ble_down(void);
bool ble_is_up(void);
bool ble_started(void);                   /* the host has been started (its RAM is taken until a restart) */
const char *ble_addr_text(void);          /* the static random address on the air, "C2:B0:..." */
bool ble_scan(void);                      /* passive 3 s scan, prints "-dBm name address" lines; the beacon pauses meanwhile */
typedef struct { char addr[18]; int rssi; char name[30]; } ble_seen_t;
int ble_scan_collect(int ms, ble_seen_t *out, int max);   /* the same scan for ms, into a table (sense: tags, crowd); -1 when the radio cannot; the beacon is left stopped */
/* the checkpoint's BLE service: before the host starts (false when it is already up without one: restart the chip) */
bool ble_service_setup(const char *uuid_text, const char *code);
bool ble_service_wanted(void);
bool ble_service_take_callsign(char out[17]);   /* a callsign a central wrote since the last call */
#endif
