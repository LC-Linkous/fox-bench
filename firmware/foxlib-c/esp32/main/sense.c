/* SPDX-License-Identifier: GPL-3.0-or-later
 * sense.c -- see sense.h. tags and crowd share one BLE scan of slot_ms before the wake; the relay is a Wi-Fi scan for
 * the other fox's name; the honeypot logs the stations that join the access point while it is up and, with `probes`,
 * listens in promiscuous mode for `window_s` on this wake's channel before the fox comes up -- every ESP32 has that
 * (the CircuitPython build may lack wifi.Monitor). Addresses stay in RAM: near.csv rows carry none. */
#include "sense.h"
#include <stdio.h>
#include <string.h>
#include "ble.h"
#include "console.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "netserve.h"
#include "serve.h"

static const net_cfg_t *C;
static bool heard_once, relay_on = true, relay_was_heard;
static uint32_t quiet_until;                       /* crowd: ms */
static char joined[8][18]; static int n_joined;    /* honeypot: the stations associated this wake */
static char skip[64];
/* the probe listen: filled by the Wi-Fi task's callback, read after the window */
static const char *const *OURS; static int N_OURS;
static volatile int mine, others;
static struct { char mac[18]; char ssid[33]; int rssi; } probes[8]; static volatile int n_probes;

void sense_init(const net_cfg_t *cfg) { C = cfg; heard_once = false; relay_on = true; relay_was_heard = false; quiet_until = 0; n_joined = 0; }

static uint32_t now_ms(void) { return (uint32_t)(esp_timer_get_time() / 1000); }
static const char *qn(const char *s, char *b, int n) { if (strchr(s, ' ')) { snprintf(b, (size_t)n, "\"%s\"", s); return b; } return s; }

static void promisc_cb(void *buf, wifi_promiscuous_pkt_type_t type) {
    if (type != WIFI_PKT_MGMT) return;
    const wifi_promiscuous_pkt_t *p = (const wifi_promiscuous_pkt_t *)buf;
    char mac[18], ssid[33];
    if (!serve_parse_probe_request(p->payload, p->rx_ctrl.sig_len, mac, ssid)) return;
    bool ours = false; for (int i = 0; i < N_OURS; i++) if (!strcmp(ssid, OURS[i])) { ours = true; break; }
    if (!ours) { others++; return; }
    for (int i = 0; i < n_probes; i++) if (!strcmp(probes[i].mac, mac) && !strcmp(probes[i].ssid, ssid)) return;   /* one row per (mac, ssid) per window */
    if (n_probes < 8) { strcpy(probes[n_probes].mac, mac); strcpy(probes[n_probes].ssid, ssid); probes[n_probes].rssi = p->rx_ctrl.rssi; n_probes++; }
    mine++;
}
static void probe_listen(int cycle, int channel) {
    /* the driver in station mode on the wake's channel, promiscuous for window_s; the caller brings the fox up after */
    mine = others = 0; n_probes = 0;
    esp_wifi_stop(); esp_wifi_set_mode(WIFI_MODE_STA);
    if (esp_wifi_start() != ESP_OK) { con_puts("honeypot: monitor failed (start)\r\n"); return; }
    esp_wifi_set_channel((uint8_t)(channel > 0 ? channel : 6), WIFI_SECOND_CHAN_NONE);
    wifi_promiscuous_filter_t f = { .filter_mask = WIFI_PROMIS_FILTER_MASK_MGMT };
    esp_wifi_set_promiscuous_filter(&f); esp_wifi_set_promiscuous_rx_cb(promisc_cb); esp_wifi_set_promiscuous(true);
    vTaskDelay(pdMS_TO_TICKS(C->sense.honeypot.window_s * 1000));
    esp_wifi_set_promiscuous(false); esp_wifi_set_promiscuous_rx_cb(NULL);
    esp_wifi_stop();
    int n = n_probes;
    for (int i = 0; i < n; i++) if (C->sense.honeypot.log) serve_near(cycle, "probe", probes[i].mac, probes[i].rssi, true, probes[i].ssid);
    con_printf("honeypot: %d probe(s) for our names, %d other probe request(s) on ch %d\r\n", mine, others, channel > 0 ? channel : 6);
}
static bool wifi_heard(const char *ssid, int *rssi) {
    esp_wifi_stop(); esp_wifi_set_mode(WIFI_MODE_STA);
    if (esp_wifi_start() != ESP_OK) { con_puts("sense: Wi-Fi scan failed\r\n"); return false; }
    wifi_scan_config_t sc = { 0 }; sc.ssid = (uint8_t *)ssid; sc.show_hidden = true;
    bool heard = false;
    if (esp_wifi_scan_start(&sc, true) == ESP_OK) {
        uint16_t n = 8; wifi_ap_record_t recs[8]; esp_wifi_scan_get_ap_records(&n, recs);
        for (int i = 0; i < n; i++) if (!strcmp((const char *)recs[i].ssid, ssid)) { if (!heard || recs[i].rssi > *rssi) *rssi = recs[i].rssi; heard = true; }
    }
    esp_wifi_stop();
    return heard;
}

const char *sense_before_up(int cycle, net_kind_t kind, int channel, const char *const *ours, int n_ours) {
    uint32_t t = now_ms(); char b[40];
    if (quiet_until && (int32_t)(t - quiet_until) < 0) { snprintf(skip, sizeof skip, "crowd: quiet for %u s more", (unsigned)((quiet_until - t) / 1000)); return skip; }
    quiet_until = 0;
    if (C->sense.tags.enabled || C->sense.crowd.enabled) {
        static ble_seen_t seen[24]; int n = ble_scan_collect(C->sense.slot_ms, seen, 24);
        if (n < 0) con_puts("sense: BLE scan failed\r\n");
        else {
            if (C->sense.tags.enabled) {
                size_t ml = strlen(C->sense.tags.match);
                for (int i = 0; i < n; i++) if (!strncmp(seen[i].name, C->sense.tags.match, ml) && seen[i].rssi >= C->sense.tags.rssi_min) {
                    con_printf("sense: tag %s %d dBm\r\n", seen[i].name, seen[i].rssi);
                    if (C->sense.tags.log) serve_near(cycle, "tag", seen[i].addr, seen[i].rssi, true, seen[i].name);
                }
            }
            if (C->sense.crowd.enabled) {
                int cnt = 0; for (int i = 0; i < n; i++) if (seen[i].rssi >= C->sense.crowd.rssi_min) cnt++;
                if (cnt > C->sense.crowd.max) {
                    quiet_until = t + (uint32_t)C->sense.crowd.quiet_s * 1000;
                    con_printf("crowd: %d advertisers above %d dBm (max %d); quiet for %d s\r\n", cnt, C->sense.crowd.rssi_min, C->sense.crowd.max, C->sense.crowd.quiet_s);
                    return "crowd";
                }
            }
        }
    }
    if (C->sense.relay.enabled) {
        int rssi = 0; bool heard = wifi_heard(C->sense.relay.wait_for, &rssi);
        if (heard) con_printf("relay: heard %s at %d dBm\r\n", qn(C->sense.relay.wait_for, b, sizeof b), rssi);
        if (C->sense.relay.then == RELAY_UP) {
            if (heard && !heard_once) { heard_once = true; con_puts("relay: on the air from now on\r\n"); }
            if (!heard_once) { snprintf(skip, sizeof skip, "relay: waiting for %s", qn(C->sense.relay.wait_for, b, sizeof b)); return skip; }
        } else if (C->sense.relay.then == RELAY_DOWN) {
            if (heard) { snprintf(skip, sizeof skip, "relay: %s is on the air", qn(C->sense.relay.wait_for, b, sizeof b)); return skip; }
        } else {
            if (heard && !relay_was_heard) { relay_on = !relay_on; con_printf("relay: toggled %s\r\n", relay_on ? "on" : "off"); }
            relay_was_heard = heard;
            if (!relay_on) return "relay: toggled off";
        }
    }
    if (C->sense.honeypot.enabled && C->sense.honeypot.probes && kind != NET_BLE) { OURS = ours; N_OURS = n_ours; probe_listen(cycle, channel); }
    return NULL;
}
void sense_while_up(int cycle, net_kind_t kind, const char *name_on_air) {
    if (!C->sense.honeypot.enabled || kind != NET_WIFI_AP) return;
    wifi_sta_list_t list; if (esp_wifi_ap_get_sta_list(&list) != ESP_OK) return;
    char now[8][18]; int n_now = 0;
    for (int i = 0; i < list.num && n_now < 8; i++) {
        const uint8_t *m = list.sta[i].mac; snprintf(now[n_now], 18, "%02X:%02X:%02X:%02X:%02X:%02X", m[0], m[1], m[2], m[3], m[4], m[5]);
        bool known = false; for (int j = 0; j < n_joined; j++) if (!strcmp(joined[j], now[n_now])) known = true;
        if (!known) {
            con_printf("honeypot: a station joined (%d dBm)\r\n", list.sta[i].rssi);
            if (C->sense.honeypot.log) serve_near(cycle, "join", now[n_now], list.sta[i].rssi, true, name_on_air);
        }
        n_now++;
    }
    memcpy(joined, now, sizeof joined); n_joined = n_now;
}
void sense_after_down(void) { n_joined = 0; }
