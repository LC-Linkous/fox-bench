/* SPDX-License-Identifier: GPL-3.0-or-later
 * netstealth.h -- the per-wake choices of the `stealth` section and of netvary / netmodes: twin of
 * foxlib/netstealth.py (Rng, random_mac, the seeds per feature), netvary.py and netmodes.py, so a C fox and a
 * CircuitPython fox with the same uid and config make the same draws. Pure; the radio glue is the application's. */
#ifndef FOXLIBC_NETSTEALTH_H
#define FOXLIBC_NETSTEALTH_H
#include <stdbool.h>
#include <stdint.h>
#include "netcfg.h"
typedef struct { uint32_t s; } stealth_rng_t;
/* netstealth.Rng(salt): seeded from the chip uid bytes (microcontroller.cpu.uid: the 6-byte base MAC on an ESP32) */
void stealth_rng_init(stealth_rng_t *r, const uint8_t *uid, int uid_len, uint32_t salt);
uint32_t stealth_rng_next(stealth_rng_t *r);
uint32_t stealth_rng_below(stealth_rng_t *r, uint32_t n);
/* random_mac: locally administered, unicast, "XX:XX:XX:XX:XX:XX" */
void stealth_random_mac(stealth_rng_t *r, char out[18]);
/* the draws, each with the salt the Python module uses (cycle counts from 0) */
void stealth_mac_for_cycle(const uint8_t *uid, int ul, int cycle, char out[18]);                 /* rotate_mac per-cycle */
int stealth_name_pick(const uint8_t *uid, int ul, int cycle, int n_names);                       /* rotate_name: index into payload.names */
void stealth_jitter(const uint8_t *uid, int ul, int cycle, int jitter_s, int *dwake, int *dsleep);
int stealth_channel_pick(const uint8_t *uid, int ul, int cycle, int n_channels);                  /* netvary: index into net.channels */
int stealth_probe_ssid_pick(const uint8_t *uid, int ul, int cycle, int n_ssids);                  /* netvary: index into net.probe_ssids (per wake) */
int stealth_mode_pick(const uint8_t *uid, int ul, int cycle, int n_modes, bool random_order);     /* netmodes: index into stealth.modes */
/* netvary: the power step drawn for this cycle/slot from the kind's steps within [min, max]; fallback = net.tx_power_dbm */
double stealth_power_pick(const uint8_t *uid, int ul, int cycle, int slot, net_kind_t kind, double min_dbm, double max_dbm, double fallback);
/* the shell game: identity index k for the fox in seat `index`, with the clock (seconds since 2000) or -1 when unset */
int stealth_shell_game_identity(const net_cfg_t *cfg, int64_t clock_2000);
#endif
