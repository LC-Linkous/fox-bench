/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "netserve.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <strings.h>
#include <string.h>

static int put(char *out, size_t cap, int n, const char *s) { int l = (int)strlen(s); if (n < 0) return n; if ((size_t)(n + l) >= cap) l = (int)cap - 1 - n; if (l < 0) l = 0; memcpy(out + n, s, (size_t)l); out[n + l] = 0; return n + l; }
static int put_esc(char *out, size_t cap, int n, const char *s) {
    for (; *s; s++) {
        if (*s == '&') n = put(out, cap, n, "&amp;"); else if (*s == '<') n = put(out, cap, n, "&lt;"); else if (*s == '>') n = put(out, cap, n, "&gt;");
        else { char c[2] = { *s, 0 }; n = put(out, cap, n, c); }
    }
    return n;
}
/* _paras: paragraphs split on blank lines (\r dropped), each stripped and escaped */
static int put_paras(char *out, size_t cap, int n, const char *text) {
    char buf[NET_MAX_BODY + 1]; int bn = 0;
    for (const char *p = text; *p && bn < NET_MAX_BODY; p++) if (*p != '\r') buf[bn++] = *p;
    buf[bn] = 0;
    char *p = buf;
    while (*p) {
        char *e = strstr(p, "\n\n"); if (e) *e = 0;
        char *a = p; while (*a && isspace((unsigned char)*a)) a++;
        char *z = a + strlen(a); while (z > a && isspace((unsigned char)z[-1])) *--z = 0;
        if (*a) { n = put(out, cap, n, "<p>"); n = put_esc(out, cap, n, a); n = put(out, cap, n, "</p>"); }
        if (!e) break;
        p = e + 2;
    }
    return n;
}
int serve_page_html(const net_cfg_t *cfg, const char *thanks, char *out, size_t cap) {
    const char *title = cfg->checkpoint.title[0] ? cfg->checkpoint.title : "Checkpoint";
    int n = 0;
    n = put(out, cap, n, "<!doctype html><html><head><meta charset=utf-8><meta name=viewport content='width=device-width,initial-scale=1'><title>");
    n = put_esc(out, cap, n, title);
    n = put(out, cap, n, "</title><style>body{font:18px/1.4 system-ui,sans-serif;margin:24px;max-width:480px}.code{font:bold 48px/1.2 monospace;letter-spacing:.1em;margin:16px 0}input{font:inherit;padding:6px}button{font:inherit;padding:6px 14px}</style></head><body><h1>");
    n = put_esc(out, cap, n, title); n = put(out, cap, n, "</h1>");
    n = put_paras(out, cap, n, cfg->checkpoint.body);
    if (cfg->checkpoint.code[0]) { n = put(out, cap, n, "<div class=code>"); n = put_esc(out, cap, n, cfg->checkpoint.code); n = put(out, cap, n, "</div>"); }
    if (thanks) { n = put(out, cap, n, "<p>Logged: <b>"); n = put_esc(out, cap, n, thanks); n = put(out, cap, n, "</b>. Good hunting.</p>"); }
    else if (cfg->checkpoint.ask_callsign) n = put(out, cap, n, "<form method=post action=/find><label>Your callsign<br><input name=callsign maxlength=16 autocapitalize=characters autocomplete=off required></label> <button>Log my find</button></form>");
    n = put(out, cap, n, "</body></html>");
    return n;
}
int serve_http_header(size_t body_len, char *out, size_t cap) {
    return snprintf(out, cap, "HTTP/1.1 200 OK\r\nContent-Type: text/html; charset=utf-8\r\nContent-Length: %u\r\nCache-Control: no-store\r\nConnection: close\r\n\r\n", (unsigned)body_len);
}
bool serve_parse_request(const char *raw, size_t n, char method[8], char path[128], const char **body, size_t *body_len) {
    const char *end = raw + n; const char *sp1 = memchr(raw, ' ', n); if (!sp1) return false;
    const char *sp2 = memchr(sp1 + 1, ' ', (size_t)(end - sp1 - 1)); if (!sp2) return false;
    const char *eol = memchr(raw, '\n', n); if (eol && (sp1 > eol || sp2 > eol)) return false;
    size_t ml = (size_t)(sp1 - raw), pl = (size_t)(sp2 - sp1 - 1); if (ml == 0 || ml > 7 || pl == 0 || pl > 127) return false;
    for (size_t i = 0; i < ml; i++) method[i] = (char)toupper((unsigned char)raw[i]);
    method[ml] = 0; memcpy(path, sp1 + 1, pl); path[pl] = 0;
    const char *blank = NULL;
    for (const char *p = raw; p + 4 <= end; p++) if (!memcmp(p, "\r\n\r\n", 4)) { blank = p + 4; break; }
    *body = blank; *body_len = blank ? (size_t)(end - blank) : 0;
    return true;
}
int serve_content_length(const char *raw, size_t n) {
    const char *end = raw + n, *p = raw;
    while (p < end) {
        const char *eol = memchr(p, '\n', (size_t)(end - p)); size_t ll = eol ? (size_t)(eol - p) : (size_t)(end - p);
        if (ll == 0 || (ll == 1 && *p == '\r')) break;
        if (ll >= 15 && !strncasecmp(p, "content-length:", 15)) return atoi(p + 15);
        if (!eol) break;
        p = eol + 1;
    }
    return 0;
}
static int hexv(int c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1; }
void serve_form_value(const char *body, size_t n, const char *name, char *out, size_t cap) {
    out[0] = 0; size_t nl = strlen(name); const char *end = body + n, *p = body;
    while (p < end) {
        const char *amp = memchr(p, '&', (size_t)(end - p)); const char *pe = amp ? amp : end;
        const char *eq = memchr(p, '=', (size_t)(pe - p));
        if (eq && (size_t)(eq - p) == nl && !memcmp(p, name, nl)) {
            size_t o = 0;
            for (const char *v = eq + 1; v < pe && o + 1 < cap; v++) {
                if (*v == '+') out[o++] = ' ';
                else if (*v == '%' && v + 2 < pe && hexv(v[1]) >= 0 && hexv(v[2]) >= 0) { out[o++] = (char)(hexv(v[1]) * 16 + hexv(v[2])); v += 2; }
                else out[o++] = *v;
            }
            out[o] = 0; return;
        }
        if (!amp) break;
        p = amp + 1;
    }
}
void serve_clean_callsign(const char *s, char out[SERVE_MAX_CALLSIGN + 1]) {
    int o = 0;
    for (; *s && o < SERVE_MAX_CALLSIGN; s++) { int c = toupper((unsigned char)*s); if (isalpha(c) || isdigit(c) || c == '/' || c == '-') out[o++] = (char)c; }
    out[o] = 0;
}
int serve_dns_answer(const uint8_t *q, size_t n, const uint8_t ip4[4], uint8_t *out, size_t cap) {
    if (n < 12 || (q[2] & 0x80) || ((q[4] << 8) | q[5]) != 1) return 0;
    size_t i = 12;
    while (i < n && q[i] != 0) i += q[i] + 1;
    if (i + 5 > n) return 0;
    size_t qend = i + 5; unsigned qtype = (unsigned)(q[i + 1] << 8 | q[i + 2]); bool a = qtype == 1 || qtype == 255;
    size_t need = 12 + (qend - 12) + (a ? 16 : 0); if (need > cap) return 0;
    uint8_t head[12] = { q[0], q[1], 0x81, 0x80, 0, 1, 0, (uint8_t)(a ? 1 : 0), 0, 0, 0, 0 };
    memcpy(out, head, 12); memcpy(out + 12, q + 12, qend - 12); size_t o = qend;
    if (a) { static const uint8_t rr[12] = { 0xC0, 0x0C, 0, 1, 0, 1, 0, 0, 0, 60, 0, 4 }; memcpy(out + o, rr, 12); memcpy(out + o + 12, ip4, 4); o += 16; }
    return (int)o;
}
bool serve_parse_probe_request(const uint8_t *raw, size_t n, char mac[18], char ssid[33]) {
    if (n < 24) return false;
    unsigned fc = raw[0]; if (((fc >> 2) & 3) != 0 || ((fc >> 4) & 0xF) != 4) return false;
    snprintf(mac, 18, "%02X:%02X:%02X:%02X:%02X:%02X", raw[10], raw[11], raw[12], raw[13], raw[14], raw[15]);
    ssid[0] = 0; size_t i = 24;
    while (i + 2 <= n) {
        unsigned tag = raw[i], ln = raw[i + 1]; if (i + 2 + ln > n) break;
        if (tag == 0) { size_t l = ln > 32 ? 32 : ln; memcpy(ssid, raw + i + 2, l); ssid[l] = 0; for (size_t k = 0; k < l; k++) if ((unsigned char)ssid[k] < 32) ssid[k] = '?'; break; }
        i += 2 + ln;
    }
    return true;
}
static void no_commas(const char *s, char *out, size_t cap) { size_t i = 0; for (; s[i] && i + 1 < cap; i++) out[i] = s[i] == ',' ? ' ' : s[i]; out[i] = 0; }
int serve_finds_row(const char *uid, const char *tid, int cycle, uint32_t ms, const char *callsign, const char *via, char *out, size_t cap) {
    return snprintf(out, cap, "%s,%s,%d,%lu,%s,%s\n", uid, tid, cycle, (unsigned long)ms, callsign, via);
}
int serve_near_row(const char *uid, const char *tid, int cycle, uint32_t ms, const char *kind, int rssi, bool have_rssi, const char *name, char *out, size_t cap) {
    char nm[64]; no_commas(name, nm, sizeof nm); char r[8] = ""; if (have_rssi) snprintf(r, sizeof r, "%d", rssi);
    return snprintf(out, cap, "%s,%s,%d,%lu,%s,%s,%s\n", uid, tid, cycle, (unsigned long)ms, kind, r, nm);
}
