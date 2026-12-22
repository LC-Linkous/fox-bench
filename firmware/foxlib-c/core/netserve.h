/* SPDX-License-Identifier: GPL-3.0-or-later
 * netserve.h -- the protocol pieces of the checkpoint and sense sections, as netcheckpoint.py and netsense.py do them,
 * byte for byte: the sign-in page, the HTTP reply, the request parse, a form field, a clean callsign, the captive DNS
 * answer, the probe-request parse, and the finds / near log rows. Pure; sockets and radios are the application's. */
#ifndef FOXLIBC_NETSERVE_H
#define FOXLIBC_NETSERVE_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "netcfg.h"
#define SERVE_MAX_CALLSIGN 16
#define SERVE_MAX_FINDS 200
#define SERVE_MAX_NEAR 500
#define SERVE_NEAR_EVERY_S 300
#define SERVE_FINDS_HEADER "fox_uid,template,cycle,ms_since_boot,callsign,via\n"
#define SERVE_NEAR_HEADER "fox_uid,template,cycle,ms_since_boot,kind,rssi,name\n"
/* page_html(portal, thanks): the one page; thanks = a callsign just logged, or NULL. Returns the length written (<= cap-1). */
int serve_page_html(const net_cfg_t *cfg, const char *thanks, char *out, size_t cap);
/* http_response(): the header for a body of body_len bytes (status "200 OK", text/html) */
int serve_http_header(size_t body_len, char *out, size_t cap);
/* parse_request(): method (upper-cased, <= 7 chars) and path (<= 127) from the request bytes; false when it is not HTTP.
 * *body points into raw after the blank line (or NULL) */
bool serve_parse_request(const char *raw, size_t n, char method[8], char path[128], const char **body, size_t *body_len);
int serve_content_length(const char *raw, size_t n);          /* Content-Length, 0 when absent */
/* form_value(): one application/x-www-form-urlencoded field, decoded (+ and %XX), "" when absent */
void serve_form_value(const char *body, size_t n, const char *name, char *out, size_t cap);
void serve_clean_callsign(const char *s, char out[SERVE_MAX_CALLSIGN + 1]);   /* upper-case letters, digits, / and -, 16 chars */
/* dns_answer(): the reply saying "that name is ip4" for a one-question query; the length, or 0 for anything else */
int serve_dns_answer(const uint8_t *q, size_t n, const uint8_t ip4[4], uint8_t *out, size_t cap);
/* parse_probe_request(): mac "XX:XX:..." and the SSID (<= 32 bytes) of an 802.11 probe-request frame; false otherwise */
bool serve_parse_probe_request(const uint8_t *raw, size_t n, char mac[18], char ssid[33]);
/* the CSV rows (a comma in a name becomes a space, as netsense.py does) */
int serve_finds_row(const char *uid, const char *template_id, int cycle, uint32_t ms, const char *callsign, const char *via, char *out, size_t cap);
int serve_near_row(const char *uid, const char *template_id, int cycle, uint32_t ms, const char *kind, int rssi, bool have_rssi, const char *name, char *out, size_t cap);
#endif
