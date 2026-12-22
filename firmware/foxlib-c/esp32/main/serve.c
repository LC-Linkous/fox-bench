/* SPDX-License-Identifier: GPL-3.0-or-later
 * serve.c -- the checkpoint section on the ESP32 (netcheckpoint.py): the sign-in page on port 80 (esp_http_server,
 * every path answered with the page so a phone's captive-portal probe lands on it), the captive DNS answerer on port 53
 * (one UDP socket, polled), finds.csv, and the drain of the BLE service's callsign writes (ble.c holds the service).
 * The HTTP handlers run in the server's task: they build the page from the config and queue a find; the fox's own
 * task logs it and writes the file, so the console and SPIFFS are touched from one place. */
#include "serve.h"
#include <stdio.h>
#include <string.h>
#include "console.h"
#include "esp_http_server.h"
#include "esp_netif.h"
#include "esp_timer.h"
#include "fs.h"
#include "lwip/sockets.h"
#include "netserve.h"

static const net_cfg_t *CFGP; static const char *UID;
static httpd_handle_t httpd; static int dns_sock = -1; static uint8_t ip4[4] = { 192, 168, 4, 1 };
static long finds_count = -2, near_count = -2;   /* -2 = not counted yet; -1 = no file (header first) */
static bool said_full_finds, said_full_near;
static int serve_cycle; static unsigned hits;
/* the queue from the HTTP task to the fox's: a few callsigns */
static char pending[4][17]; static volatile int pend_w, pend_r;
static char page_buf[2048];   /* the HTTP task's page */
/* the near log's rate limit: (kind, address) seen within SERVE_NEAR_EVERY_S is not written again */
#define NEAR_MEMORY 64
static struct { char kind[6]; char key[18]; uint32_t at_s; } recent[NEAR_MEMORY]; static int n_recent;

void serve_init(const net_cfg_t *cfg, const char *uid) { CFGP = cfg; UID = uid; finds_count = near_count = -2; said_full_finds = said_full_near = false; n_recent = 0; }

/* ---- the logs */
static bool log_append(const char *file, const char *header, long *count, long max, const char *row, bool *said_full, const char *what) {
    if (*count == -2) *count = fs_count_lines(file), *count = *count > 0 ? *count - 1 : *count;   /* minus the header */
    if (*count >= max) { if (!*said_full) { *said_full = true; con_printf("%s log: full (%ld lines)\r\n", what, max); } return false; }
    if (*count < 0) { if (!fs_write(file, header, strlen(header))) { con_printf("%s log: cannot write %s\r\n", what, file); return false; } *count = 0; }
    if (!fs_append(file, row, strlen(row))) { con_printf("%s log: cannot write %s\r\n", what, file); return false; }
    (*count)++; return true;
}
bool serve_find(int cycle, const char *callsign, const char *via) {
    char row[160]; serve_finds_row(UID, CFGP->template_id, cycle, (uint32_t)(esp_timer_get_time() / 1000), callsign, via, row, sizeof row);
    return log_append("finds.csv", SERVE_FINDS_HEADER, &finds_count, SERVE_MAX_FINDS, row, &said_full_finds, "find");
}
bool serve_near(int cycle, const char *kind, const char *key, int rssi, bool have_rssi, const char *name) {
    uint32_t now_s = (uint32_t)(esp_timer_get_time() / 1000000);
    if (strcmp(kind, "join")) {
        for (int i = 0; i < n_recent; i++) if (!strcmp(recent[i].kind, kind) && !strcmp(recent[i].key, key)) { if (now_s - recent[i].at_s < SERVE_NEAR_EVERY_S) return false; recent[i].at_s = now_s; goto write; }
        if (n_recent >= NEAR_MEMORY) n_recent = 0;
        strncpy(recent[n_recent].kind, kind, 5); recent[n_recent].kind[5] = 0; strncpy(recent[n_recent].key, key, 17); recent[n_recent].key[17] = 0; recent[n_recent].at_s = now_s; n_recent++;
    }
write:;
    char row[160]; serve_near_row(UID, CFGP->template_id, cycle, (uint32_t)(esp_timer_get_time() / 1000), kind, rssi, have_rssi, name, row, sizeof row);
    return log_append("near.csv", SERVE_NEAR_HEADER, &near_count, SERVE_MAX_NEAR, row, &said_full_near, "near");
}

/* ---- the portal */
static esp_err_t send_page(httpd_req_t *req, const char *thanks) {
    int n = serve_page_html(CFGP, thanks, page_buf, sizeof page_buf);
    httpd_resp_set_type(req, "text/html; charset=utf-8"); httpd_resp_set_hdr(req, "Cache-Control", "no-store"); httpd_resp_set_hdr(req, "Connection", "close");
    hits++;
    return httpd_resp_send(req, page_buf, n);
}
static esp_err_t on_get(httpd_req_t *req) { return send_page(req, NULL); }
static esp_err_t on_post(httpd_req_t *req) {
    char body[256]; int n = 0, want = req->content_len < (int)sizeof body - 1 ? req->content_len : (int)sizeof body - 1;
    while (n < want) { int r = httpd_req_recv(req, body + n, (size_t)(want - n)); if (r <= 0) break; n += r; }
    body[n] = 0;
    const char *thanks = NULL; static char call[17];
    if (CFGP->checkpoint.ask_callsign) {
        char v[64]; serve_form_value(body, (size_t)n, "callsign", v, sizeof v); serve_clean_callsign(v, call);
        if (call[0]) { thanks = call; int w = pend_w; strcpy(pending[w % 4], call); pend_w = w + 1; }
    }
    return send_page(req, thanks);
}
bool serve_portal_open(int cycle) {
    serve_cycle = cycle;
    if (httpd) return true;
    esp_netif_ip_info_t ip; esp_netif_t *ap = esp_netif_get_handle_from_ifkey("WIFI_AP_DEF");
    if (ap && esp_netif_get_ip_info(ap, &ip) == ESP_OK) memcpy(ip4, &ip.ip.addr, 4);
    httpd_config_t c = HTTPD_DEFAULT_CONFIG(); c.uri_match_fn = httpd_uri_match_wildcard; c.max_open_sockets = 3; c.lru_purge_enable = true; c.max_uri_handlers = 4; c.server_port = 80;
    if (httpd_start(&httpd, &c) != ESP_OK) { httpd = NULL; con_puts("checkpoint: portal failed (httpd)\r\n"); return false; }
    static const httpd_uri_t get_any = { .uri = "/*", .method = HTTP_GET, .handler = on_get }, post_any = { .uri = "/*", .method = HTTP_POST, .handler = on_post };
    httpd_register_uri_handler(httpd, &get_any); httpd_register_uri_handler(httpd, &post_any);
    if (CFGP->checkpoint.captive_dns) {
        dns_sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
        if (dns_sock >= 0) {
            struct sockaddr_in a = { 0 }; a.sin_family = AF_INET; a.sin_port = htons(53); a.sin_addr.s_addr = htonl(INADDR_ANY);
            int fl = fcntl(dns_sock, F_GETFL, 0); fcntl(dns_sock, F_SETFL, fl | O_NONBLOCK);
            if (bind(dns_sock, (struct sockaddr *)&a, sizeof a) != 0) { close(dns_sock); dns_sock = -1; }
        }
    }
    con_printf("checkpoint: portal at http://%u.%u.%u.%u/%s\r\n", ip4[0], ip4[1], ip4[2], ip4[3], dns_sock >= 0 ? " with captive DNS" : "");
    return true;
}
void serve_portal_close(void) {
    if (dns_sock >= 0) { close(dns_sock); dns_sock = -1; }
    if (httpd) { httpd_stop(httpd); httpd = NULL; }
}
bool serve_portal_is_open(void) { return httpd != NULL; }
/* one tick from the fox's task: pending DNS queries, queued finds, the BLE service's callsigns */
void serve_tick(int cycle, bool log_finds) {
    serve_cycle = cycle;
    if (dns_sock >= 0) for (int i = 0; i < 4; i++) {
        uint8_t q[256], ans[300]; struct sockaddr_in from; socklen_t fl = sizeof from;
        int n = recvfrom(dns_sock, q, sizeof q, MSG_DONTWAIT, (struct sockaddr *)&from, &fl); if (n <= 0) break;
        int an = serve_dns_answer(q, (size_t)n, ip4, ans, sizeof ans);
        if (an) sendto(dns_sock, ans, (size_t)an, 0, (struct sockaddr *)&from, fl);
    }
    while (pend_r != pend_w) {
        const char *call = pending[pend_r % 4]; pend_r++;
        con_printf("checkpoint: find %s\r\n", call);
        if (log_finds) serve_find(cycle, call, "portal");
    }
    char over_ble[17];
    if (ble_service_wanted() && ble_service_take_callsign(over_ble)) {
        char clean[17]; serve_clean_callsign(over_ble, clean);
        if (clean[0]) { con_printf("checkpoint: find %s over BLE\r\n", clean); if (log_finds) serve_find(cycle, clean, "ble"); }
    }
}
unsigned serve_hits(void) { return hits; }
