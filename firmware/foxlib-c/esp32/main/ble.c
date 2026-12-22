/* SPDX-License-Identifier: GPL-3.0-or-later
 * ble.c -- the ble kind on NimBLE: the advertisement bytes the caller builds (core/netpayload.c: the iBeacon-layout
 * manufacturer data netradio.py's BleBeacon sends, or an Eddystone frame) and the complete local name in the scan
 * response, non-connectable, from a static random address that is the configured MAC with its two top bits set.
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
#include "os/os_mbuf.h"
#include "services/gap/ble_svc_gap.h"
#include "services/gatt/ble_svc_gatt.h"

static bool started, synced, advertising;
static int hexv(char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'A' && c <= 'F' ? c - 'A' + 10 : c >= 'a' && c <= 'f' ? c - 'a' + 10 : 0; }
static uint8_t own_addr[6];               /* little-endian, as the host wants it */
static char own_text[18] = "00:00:00:00:00:00";

/* ---- the checkpoint's BLE service (netcheckpoint.BleService): a read characteristic with the code, a write
 * characteristic for a callsign, under the configured 128-bit UUID; the advertisement becomes connectable and the
 * scan response carries the UUID before the (shortened) name. Registered before the host starts. */
static bool svc_wanted, svc_registered, connectable; static ble_uuid128_t svc_uuid, code_uuid, call_uuid;
static char svc_code[17] = "-"; static volatile bool call_pending; static char call_buf[17]; static uint16_t conn_handle = 0xFFFF;
static int svc_access(uint16_t ch, uint16_t ah, struct ble_gatt_access_ctxt *ctxt, void *arg) {
    (void)ch; (void)ah; (void)arg;
    if (ctxt->op == BLE_GATT_ACCESS_OP_READ_CHR) { os_mbuf_append(ctxt->om, svc_code, (uint16_t)strlen(svc_code)); return 0; }
    if (ctxt->op == BLE_GATT_ACCESS_OP_WRITE_CHR) {
        uint16_t n = OS_MBUF_PKTLEN(ctxt->om); if (n > 16) n = 16;
        uint16_t got = 0; ble_hs_mbuf_to_flat(ctxt->om, call_buf, n, &got); call_buf[got] = 0; call_pending = true; return 0;
    }
    return 0;
}
static struct ble_gatt_chr_def svc_chrs[3];
static struct ble_gatt_svc_def svc_defs[2];
static void uuid128_from_text(ble_uuid128_t *u, const char *text) {
    /* "F0B0F0B0-0000-4000-8000-0000000000C0": the 16 bytes little-endian, as the host wants them */
    uint8_t b[16]; int n = 0;
    for (const char *p = text; *p && n < 16; p++) { if (*p == '-') continue; int h = hexv(*p), l = hexv(p[1]); b[n++] = (uint8_t)(h << 4 | l); p++; }
    u->u.type = BLE_UUID_TYPE_128; for (int i = 0; i < 16; i++) u->value[i] = b[15 - i];
}
bool ble_service_setup(const char *uuid_text, const char *code) {
    if (started && !svc_registered) return false;     /* the host is up without it: the caller restarts the chip */
    char tail[37]; strncpy(tail, uuid_text, 36); tail[36] = 0;
    uuid128_from_text(&svc_uuid, tail);
    tail[34] = 'C'; tail[35] = '1'; uuid128_from_text(&code_uuid, tail);
    tail[35] = '2'; uuid128_from_text(&call_uuid, tail);
    snprintf(svc_code, sizeof svc_code, "%s", code && *code ? code : "-");
    svc_wanted = true; return true;
}
bool ble_service_wanted(void) { return svc_wanted; }
bool ble_service_take_callsign(char out[17]) { if (!call_pending) return false; call_pending = false; strcpy(out, call_buf); return true; }

static void on_sync(void) { synced = true; }
static void on_reset(int reason) { (void)reason; synced = false; }
static void host_task(void *p) { (void)p; nimble_port_run(); nimble_port_freertos_deinit(); }

bool ble_init_once(void) {
    if (started) return true;
    esp_log_level_set("NimBLE", ESP_LOG_ERROR);
    if (nimble_port_init() != ESP_OK) return false;
    ble_hs_cfg.sync_cb = on_sync; ble_hs_cfg.reset_cb = on_reset;
    if (svc_wanted) {
        ble_svc_gap_init(); ble_svc_gatt_init();
        memset(svc_chrs, 0, sizeof svc_chrs); memset(svc_defs, 0, sizeof svc_defs);
        svc_chrs[0].uuid = &code_uuid.u; svc_chrs[0].access_cb = svc_access; svc_chrs[0].flags = BLE_GATT_CHR_F_READ;
        svc_chrs[1].uuid = &call_uuid.u; svc_chrs[1].access_cb = svc_access; svc_chrs[1].flags = BLE_GATT_CHR_F_WRITE | BLE_GATT_CHR_F_WRITE_NO_RSP;
        svc_defs[0].type = BLE_GATT_SVC_TYPE_PRIMARY; svc_defs[0].uuid = &svc_uuid.u; svc_defs[0].characteristics = svc_chrs;
        if (ble_gatts_count_cfg(svc_defs) == 0 && ble_gatts_add_svcs(svc_defs) == 0) svc_registered = true;
        connectable = svc_registered;
    }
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

/* BleBeacon.scan_response(): the complete local name, up to 29 bytes; with a service, the 128-bit UUID first and
 * the name cut to what is left (11 bytes) */
static int name_rsp(const char *name, uint8_t out[31]) {
    int o = 0;
    if (connectable) { out[o++] = 17; out[o++] = 0x07; memcpy(out + o, svc_uuid.value, 16); o += 16; }
    size_t n = strlen(name), room = (size_t)(31 - o - 2); if (n > room) n = room;
    out[o] = (uint8_t)(n + 1); out[o + 1] = 0x09; memcpy(out + o + 2, name, n);
    return o + (int)(n + 2);
}

static bool adv_start(void);
static int gap_event(struct ble_gap_event *ev, void *arg) {
    (void)arg;
    if (ev->type == BLE_GAP_EVENT_CONNECT) { advertising = false; if (ev->connect.status == 0) conn_handle = ev->connect.conn_handle; else adv_start(); }
    else if (ev->type == BLE_GAP_EVENT_DISCONNECT) { conn_handle = 0xFFFF; adv_start(); }   /* a central read the code and went away: advertise again */
    return 0;
}
static struct ble_gap_adv_params adv_params; static uint8_t cur_adv[31]; static int cur_adv_len; static uint8_t cur_rsp[31]; static int cur_rsp_len;

static bool adv_start(void) {
    if (ble_gap_adv_set_data(cur_adv, cur_adv_len) != 0 || ble_gap_adv_rsp_set_data(cur_rsp, cur_rsp_len) != 0) return false;
    if (ble_gap_adv_start(BLE_OWN_ADDR_RANDOM, NULL, BLE_HS_FOREVER, &adv_params, gap_event, NULL) != 0) return false;
    advertising = true; return true;
}
void ble_set_power(double dbm) {
    /* ESP_PWR_LVL_N24 .. P20 in 3 dB steps on these chips: the nearest step at or below the asked power */
    int lvl = ((int)dbm + 24) / 3; if (lvl < 0) lvl = 0; if (lvl > 15) lvl = 15;
    esp_ble_tx_power_set(ESP_BLE_PWR_TYPE_ADV, (esp_power_level_t)lvl);
    if (advertising) { ble_gap_adv_stop(); advertising = false; adv_start(); }   /* an advertisement carries its power: a new start applies it */
}
bool ble_set_adv(const uint8_t *adv, int len) {
    if (len < 0 || len > 31) return false;
    memcpy(cur_adv, adv, (size_t)len); cur_adv_len = len;
    if (!advertising) return true;
    ble_gap_adv_stop(); advertising = false;
    return adv_start();
}

bool ble_up(const net_cfg_t *cfg, const uint8_t mac[6], bool have_mac, const char *name, const uint8_t *adv, int adv_len, double power_dbm) {
    if (!ble_init_once()) return false;
    if (advertising) return true;
    uint8_t use[6];
    if (have_mac) memcpy(use, mac, 6);
    else { ble_addr_t r; ble_hs_id_gen_rnd(0, &r); for (int i = 0; i < 6; i++) use[i] = r.val[5 - i]; }   /* no MAC configured: a static random one of the stack's */
    if (!apply_addr(use)) con_printf("  note: the stack refused address %s, on the air with its own\r\n", cfg->net.mac);
    memcpy(cur_adv, adv, (size_t)adv_len); cur_adv_len = adv_len; cur_rsp_len = name_rsp(name, cur_rsp);
    int lvl = ((int)power_dbm + 24) / 3; if (lvl < 0) lvl = 0; if (lvl > 15) lvl = 15;
    esp_ble_tx_power_set(ESP_BLE_PWR_TYPE_ADV, (esp_power_level_t)lvl);
    memset(&adv_params, 0, sizeof adv_params);
    adv_params.conn_mode = connectable ? BLE_GAP_CONN_MODE_UND : BLE_GAP_CONN_MODE_NON; adv_params.disc_mode = BLE_GAP_DISC_MODE_GEN;
    adv_params.itvl_min = (uint16_t)(cfg->net.adv_min * 1000 / 625); adv_params.itvl_max = (uint16_t)(cfg->net.adv_max * 1000 / 625);
    if (!connectable && adv_params.itvl_min < 0xA0) adv_params.itvl_min = 0xA0;    /* a non-connectable advertisement may not go faster than 100 ms (Bluetooth 4.x; the stack refuses less) */
    if (adv_params.itvl_min < 0x20) adv_params.itvl_min = 0x20;
    if (adv_params.itvl_max < adv_params.itvl_min) adv_params.itvl_max = adv_params.itvl_min;
    return adv_start();
}
void ble_down(void) { if (conn_handle != 0xFFFF) { ble_gap_terminate(conn_handle, 0x13); conn_handle = 0xFFFF; } if (!advertising) return; ble_gap_adv_stop(); advertising = false; }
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
int ble_scan_collect(int ms, ble_seen_t *out, int max) {
    if (!ble_init_once()) return -1;
    if (advertising) { ble_gap_adv_stop(); advertising = false; }   /* one radio: the caller brings the beacon back */
    struct ble_gap_disc_params dp; memset(&dp, 0, sizeof dp);
    dp.passive = 1; dp.itvl = 0x50; dp.window = 0x30; dp.filter_duplicates = 0;
    n_seen = 0; scan_done = false;
    if (ble_gap_disc(BLE_OWN_ADDR_RANDOM, ms, &dp, disc_event, NULL) != 0) return -1;
    for (int i = 0; i < ms / 10 + 50 && !scan_done; i++) vTaskDelay(pdMS_TO_TICKS(10));
    if (!scan_done) ble_gap_disc_cancel();
    int n = n_seen < max ? n_seen : max;
    for (int i = 0; i < n; i++) { snprintf(out[i].addr, sizeof out[i].addr, "%02X:%02X:%02X:%02X:%02X:%02X", seen[i].addr[5], seen[i].addr[4], seen[i].addr[3], seen[i].addr[2], seen[i].addr[1], seen[i].addr[0]); out[i].rssi = seen[i].rssi; strcpy(out[i].name, seen[i].name); }
    return n;
}
bool ble_scan(void) {
    if (!ble_init_once()) return false;
    if (advertising) ble_down();      /* one radio: the scan has it for 3 s, the beacon comes back after */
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
