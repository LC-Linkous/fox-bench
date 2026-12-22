/* SPDX-License-Identifier: GPL-3.0-or-later
 * ble.c -- the ble kind on NimBLE: the same advertisement netradio.py's BleBeacon sends (one manufacturer-data
 * structure in the iBeacon layout -- UUID, major, minor, signal power -- and the complete local name in the scan
 * response, non-connectable), from a static random address that is the configured MAC with its two top bits set.
 * The host runs once started and stays; advertising starts and stops with the fox's wakes. `scan` on a ble fox is a
 * passive BLE scan: "-dBm name address" lines, as the CircuitPython foxes' rssi for the BLE kinds. */
#include "ble.h"
#include <stdio.h>
#include <string.h>
#include "console.h"
#include "esp_bt.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "host/ble_hs.h"
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"

static bool started, synced, advertising;
static uint8_t own_addr[6];               /* little-endian, as the host wants it */
static char own_text[18] = "00:00:00:00:00:00";

static void on_sync(void) { synced = true; }
static void on_reset(int reason) { (void)reason; synced = false; }
static void host_task(void *p) { (void)p; nimble_port_run(); nimble_port_freertos_deinit(); }

bool ble_init_once(void) {
    if (started) return true;
    esp_log_level_set("NimBLE", ESP_LOG_ERROR);
    if (nimble_port_init() != ESP_OK) return false;
    ble_hs_cfg.sync_cb = on_sync; ble_hs_cfg.reset_cb = on_reset;
    nimble_port_freertos_init(host_task);
    started = true;
    for (int i = 0; i < 100 && !synced; i++) vTaskDelay(pdMS_TO_TICKS(20));   /* the controller is up within a few ms; 2 s is the ceiling */
    return synced;
}

/* The address on the air: the configured MAC as a static random address (two top bits set, the CircuitPython fox
 * says the same in a note when that changed it). Set while not advertising. */
static bool apply_addr(const uint8_t mac[6]) {
    for (int i = 0; i < 6; i++) own_addr[i] = mac[5 - i];
    own_addr[5] |= 0xC0;
    if (ble_hs_id_set_rnd(own_addr) != 0) return false;
    snprintf(own_text, sizeof own_text, "%02X:%02X:%02X:%02X:%02X:%02X", own_addr[5], own_addr[4], own_addr[3], own_addr[2], own_addr[1], own_addr[0]);
    return true;
}
const char *ble_addr_text(void) { return own_text; }

static int hexv(char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'A' && c <= 'F' ? c - 'A' + 10 : c >= 'a' && c <= 'f' ? c - 'a' + 10 : 0; }
/* netradio.py BleBeacon.frame(): [len, 0xFF, 0x4C 0x00 0x02 0x15, uuid(16), major(2, big), minor(2, big), power(1)] = 27 bytes */
static int ibeacon_frame(const net_cfg_t *c, uint8_t out[31]) {
    uint8_t *p = out; *p++ = 26; *p++ = 0xFF; *p++ = 0x4C; *p++ = 0x00; *p++ = 0x02; *p++ = 0x15;
    const char *u = c->net.uuid; int n = 0;
    for (int i = 0; u[i] && n < 16; i++) { if (u[i] == '-') continue; *p++ = (uint8_t)(hexv(u[i]) << 4 | hexv(u[i + 1])); i++; n++; }
    while (n++ < 16) *p++ = 0;
    *p++ = (uint8_t)(c->net.major >> 8); *p++ = (uint8_t)c->net.major; *p++ = (uint8_t)(c->net.minor >> 8); *p++ = (uint8_t)c->net.minor;
    *p++ = (uint8_t)c->net.signal_power_dbm;
    return (int)(p - out);
}
/* BleBeacon.scan_response(): the complete local name, up to 29 bytes */
static int name_rsp(const char *name, uint8_t out[31]) {
    size_t n = strlen(name); if (n > 29) n = 29;
    out[0] = (uint8_t)(n + 1); out[1] = 0x09; memcpy(out + 2, name, n);
    return (int)(n + 2);
}

static int gap_event(struct ble_gap_event *ev, void *arg) { (void)ev; (void)arg; return 0; }

bool ble_up(const net_cfg_t *cfg, const uint8_t mac[6], bool have_mac, const char *name) {
    if (!ble_init_once()) return false;
    if (advertising) return true;
    uint8_t use[6];
    if (have_mac) memcpy(use, mac, 6);
    else { ble_addr_t r; ble_hs_id_gen_rnd(0, &r); for (int i = 0; i < 6; i++) use[i] = r.val[5 - i]; }   /* no MAC configured: a static random one of the stack's */
    if (!apply_addr(use)) con_printf("  note: the stack refused address %s, on the air with its own\r\n", cfg->net.mac);
    uint8_t adv[31], rsp[31];
    int an = ibeacon_frame(cfg, adv), rn = name_rsp(name, rsp);
    if (ble_gap_adv_set_data(adv, an) != 0 || ble_gap_adv_rsp_set_data(rsp, rn) != 0) return false;
    /* ESP_PWR_LVL_N24 .. P20 in 3 dB steps on these chips: the nearest step at or below the configured power */
    int lvl = ((int)cfg->net.tx_power_dbm + 24) / 3; if (lvl < 0) lvl = 0; if (lvl > 15) lvl = 15;
    esp_ble_tx_power_set(ESP_BLE_PWR_TYPE_ADV, (esp_power_level_t)lvl);
    struct ble_gap_adv_params p; memset(&p, 0, sizeof p);
    p.conn_mode = BLE_GAP_CONN_MODE_NON; p.disc_mode = BLE_GAP_DISC_MODE_GEN;
    p.itvl_min = (uint16_t)(cfg->net.adv_min * 1000 / 625); p.itvl_max = (uint16_t)(cfg->net.adv_max * 1000 / 625);
    if (p.itvl_min < 0xA0) p.itvl_min = 0xA0;    /* a non-connectable advertisement may not go faster than 100 ms (Bluetooth 4.x; the stack refuses less) */
    if (p.itvl_max < p.itvl_min) p.itvl_max = p.itvl_min;
    if (ble_gap_adv_start(BLE_OWN_ADDR_RANDOM, NULL, BLE_HS_FOREVER, &p, gap_event, NULL) != 0) return false;
    advertising = true; return true;
}
void ble_down(void) { if (!advertising) return; ble_gap_adv_stop(); advertising = false; }
bool ble_is_up(void) { return advertising; }
bool ble_started(void) { return started; }

/* ---- scan: passive, 3 s, the strongest dozen distinct addresses */
#define SCAN_MAX 12
static struct { uint8_t addr[6]; int8_t rssi; char name[30]; } seen[SCAN_MAX];
static int n_seen; static volatile bool scan_done;
static int disc_event(struct ble_gap_event *ev, void *arg) {
    (void)arg;
    if (ev->type == BLE_GAP_EVENT_DISC_COMPLETE) { scan_done = true; return 0; }
    if (ev->type != BLE_GAP_EVENT_DISC) return 0;
    const struct ble_gap_disc_desc *d = &ev->disc;
    int i; for (i = 0; i < n_seen; i++) if (!memcmp(seen[i].addr, d->addr.val, 6)) break;
    if (i == n_seen) { if (n_seen == SCAN_MAX) return 0; memcpy(seen[i].addr, d->addr.val, 6); seen[i].rssi = d->rssi; seen[i].name[0] = 0; n_seen++; }
    if (d->rssi > seen[i].rssi) seen[i].rssi = d->rssi;
    struct ble_hs_adv_fields f;
    if (!seen[i].name[0] && ble_hs_adv_parse_fields(&f, d->data, d->length_data) == 0 && f.name && f.name_len) {
        size_t n = f.name_len < sizeof seen[i].name - 1 ? f.name_len : sizeof seen[i].name - 1; memcpy(seen[i].name, f.name, n); seen[i].name[n] = 0;
    }
    return 0;
}
bool ble_scan(void) {
    if (!ble_init_once()) return false;
    bool was = advertising; if (was) ble_down();      /* one radio: the scan has it for 3 s, the beacon comes back after */
    struct ble_gap_disc_params dp; memset(&dp, 0, sizeof dp);
    dp.passive = 1; dp.itvl = 0x50; dp.window = 0x30; dp.filter_duplicates = 0;
    n_seen = 0; scan_done = false;
    if (ble_gap_disc(BLE_OWN_ADDR_RANDOM, 3000, &dp, disc_event, NULL) != 0) return false;
    for (int i = 0; i < 400 && !scan_done; i++) vTaskDelay(pdMS_TO_TICKS(10));
    if (!scan_done) ble_gap_disc_cancel();
    for (int a = 0; a < n_seen; a++) for (int b = a + 1; b < n_seen; b++) if (seen[b].rssi > seen[a].rssi) { typeof(seen[0]) t = seen[a]; seen[a] = seen[b]; seen[b] = t; }
    for (int i = 0; i < n_seen; i++) {
        const uint8_t *v = seen[i].addr;
        con_printf("%d %s %02X:%02X:%02X:%02X:%02X:%02X\r\n", seen[i].rssi, seen[i].name[0] ? seen[i].name : "(no name)", v[5], v[4], v[3], v[2], v[1], v[0]);
    }
    if (!n_seen) con_puts("nothing heard\r\n");
    return true;
}
