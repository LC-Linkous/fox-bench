/* SPDX-License-Identifier: GPL-3.0-or-later
 * netpayload.h -- what a network fox says (the `payload` section): twin of foxlib/netpayload.py, byte for byte.
 * Pure functions over the parsed config; the radio glue is the application's (esp32/main/netfox.c). */
#ifndef FOXLIBC_NETPAYLOAD_H
#define FOXLIBC_NETPAYLOAD_H
#include <stdbool.h>
#include <stdint.h>
#include "netcfg.h"
/* Eddystone-URL body (scheme byte + encoded text) into out[18]; returns its length, or 0 when the URL has no known
 * scheme or does not fit in 17 bytes after the scheme byte */
int payload_encode_url(const char *url, uint8_t out[18]);
/* the advertising frames, each into out[31]; the length (0 = none) */
int payload_eddystone_url_frame(const char *url, int tx_power_dbm, uint8_t out[31]);
int payload_eddystone_tlm_frame(int batt_mv, bool have_temp, double temp_c, uint32_t adv_count, double uptime_s, uint8_t out[31]);
/* BleBeacon.frame(): the iBeacon-layout manufacturer data from the net section, with major/minor overridden by
 * payload.code when either is non-zero */
int payload_ibeacon_frame(const net_cfg_t *cfg, uint8_t out[31]);
/* "W1ABC" -> ".-- .---- .- -... -.-." cut to 32 bytes at a space; "-" when nothing encodes */
void payload_morse_name(const char *word, char out[33]);
/* Payload.name_for(cycle): the name on the air this cycle for kind rotate / morse-name, else base */
const char *payload_name_for(const net_cfg_t *cfg, int cycle, const char *base, char scratch[33]);
#endif
