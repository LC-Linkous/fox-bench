/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "netstealth.h"
#include <stdio.h>

void stealth_rng_init(stealth_rng_t *r, const uint8_t *uid, int ul, uint32_t salt) {
    uint32_t seed = salt & 0x7FFFFFFF;
    for (int i = 0; i < ul; i++) seed = (seed * 31 + uid[i]) & 0x7FFFFFFF;
    r->s = seed ? seed : 1;
}
uint32_t stealth_rng_next(stealth_rng_t *r) { r->s = (1103515245u * r->s + 12345u) & 0x7FFFFFFF; return r->s; }
uint32_t stealth_rng_below(stealth_rng_t *r, uint32_t n) { return n ? (stealth_rng_next(r) >> 16) % n : 0; }   /* the high bits: an LCG's low bits barely move */

void stealth_random_mac(stealth_rng_t *r, char out[18]) {
    unsigned b[6]; for (int i = 0; i < 6; i++) b[i] = stealth_rng_below(r, 256);
    b[0] = (b[0] | 0x02) & 0xFE;
    snprintf(out, 18, "%02X:%02X:%02X:%02X:%02X:%02X", b[0], b[1], b[2], b[3], b[4], b[5]);
}

#define RNG(name, salt) stealth_rng_t name; stealth_rng_init(&name, uid, ul, (uint32_t)(salt))
void stealth_mac_for_cycle(const uint8_t *uid, int ul, int cycle, char out[18]) { RNG(r, cycle * 7919 + 13); stealth_random_mac(&r, out); }
int stealth_name_pick(const uint8_t *uid, int ul, int cycle, int n) { RNG(r, cycle * 104729 + 3); return (int)stealth_rng_below(&r, (uint32_t)n); }
void stealth_jitter(const uint8_t *uid, int ul, int cycle, int j, int *dw, int *ds) {
    RNG(r, cycle * 31337 + 5);
    *dw = (int)stealth_rng_below(&r, (uint32_t)(2 * j + 1)) - j; *ds = (int)stealth_rng_below(&r, (uint32_t)(2 * j + 1)) - j;
}
int stealth_channel_pick(const uint8_t *uid, int ul, int cycle, int n) { RNG(r, cycle * 7877 + 11); return (int)stealth_rng_below(&r, (uint32_t)n); }
int stealth_probe_ssid_pick(const uint8_t *uid, int ul, int cycle, int n) { RNG(r, cycle * 6151 + 17); return (int)stealth_rng_below(&r, (uint32_t)n); }
int stealth_mode_pick(const uint8_t *uid, int ul, int cycle, int n, bool random_order) {
    if (!random_order) return n ? cycle % n : 0;
    RNG(r, cycle * 2749 + 29); return (int)stealth_rng_below(&r, (uint32_t)n);
}

static const double WIFI_STEPS[] = { 2, 5, 7, 8.5, 11, 13, 15, 17, 18.5, 19, 19.5 }, BLE_STEPS[] = { -12, -9, -6, -3, 0, 3, 6, 9 };
double stealth_power_pick(const uint8_t *uid, int ul, int cycle, int slot, net_kind_t kind, double lo, double hi, double fallback) {
    const double *st = kind == NET_BLE ? BLE_STEPS : WIFI_STEPS; int ns = kind == NET_BLE ? 8 : 11;
    double ch[11]; int n = 0;
    for (int i = 0; i < ns; i++) if (st[i] >= lo && st[i] <= hi) ch[n++] = st[i];
    if (!n) { ch[0] = fallback; n = 1; }
    RNG(r, cycle * 4099 + slot * 131 + 23);
    return ch[stealth_rng_below(&r, (uint32_t)n)];
}

int stealth_shell_game_identity(const net_cfg_t *c, int64_t t) {
    int n = c->stealth.sg_n; if (!c->stealth.sg || n <= 0) return -1;
    if (t < 0) return c->stealth.sg_index % n;
    return (int)((c->stealth.sg_index + t / c->stealth.sg_period_s) % n);
}
