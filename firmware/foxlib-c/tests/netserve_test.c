/* SPDX-License-Identifier: GPL-3.0-or-later
 * netserve_test.c -- core/netserve.c against netcheckpoint.py / netsense.py outputs. */
#include "netserve.h"
#include <stdio.h>
#include <string.h>
static int fails;
static void ok(int c, const char *what) { if (!c) { printf("FAIL %s\n", what); fails++; } }
int main(void) {
    static net_cfg_t cfg; memset(&cfg, 0, sizeof cfg);
    strcpy(cfg.checkpoint.title, "Fox 3"); strcpy(cfg.checkpoint.body, "Well done.\n\nSecond <para>"); strcpy(cfg.checkpoint.code, "ZK-42"); cfg.checkpoint.ask_callsign = true;
    static char page[2048];
    int n = serve_page_html(&cfg, NULL, page, sizeof page);
    ok(n == 648, "page length 648");
    ok(strstr(page, "<h1>Fox 3</h1><p>Well done.</p><p>Second &lt;para&gt;</p><div class=code>ZK-42</div><form method=post action=/find>") != NULL, "page body");
    ok(!strcmp(page + n - 14, "</form></body></html>" + 7), "page tail");
    n = serve_page_html(&cfg, "W1ABC", page, sizeof page);
    ok(strstr(page, "<div class=code>ZK-42</div><p>Logged: <b>W1ABC</b>. Good hunting.</p></body></html>") != NULL, "thanks page");
    char hdr[160]; serve_http_header(2, hdr, sizeof hdr);
    ok(!strcmp(hdr, "HTTP/1.1 200 OK\r\nContent-Type: text/html; charset=utf-8\r\nContent-Length: 2\r\nCache-Control: no-store\r\nConnection: close\r\n\r\n"), "http header");
    char cs[17]; serve_clean_callsign("w1abc/p <x>", cs); ok(!strcmp(cs, "W1ABC/PX"), cs);
    serve_clean_callsign("n0call-123456789012345678", cs); ok(!strcmp(cs, "N0CALL-123456789"), cs);
    static const uint8_t Q[] = { 0xab, 0xcd, 1, 0, 0, 1, 0, 0, 0, 0, 0, 0, 7, 'e', 'x', 'a', 'm', 'p', 'l', 'e', 3, 'c', 'o', 'm', 0, 0, 1, 0, 1 };
    uint8_t ans[128]; int an = serve_dns_answer(Q, sizeof Q, (const uint8_t[]){ 192, 168, 4, 1 }, ans, sizeof ans);
    static const uint8_t WANT[] = { 0xab, 0xcd, 0x81, 0x80, 0, 1, 0, 1, 0, 0, 0, 0, 7, 'e', 'x', 'a', 'm', 'p', 'l', 'e', 3, 'c', 'o', 'm', 0, 0, 1, 0, 1, 0xc0, 0x0c, 0, 1, 0, 1, 0, 0, 0, 60, 0, 4, 192, 168, 4, 1 };
    ok(an == (int)sizeof WANT && !memcmp(ans, WANT, sizeof WANT), "dns A answer");
    uint8_t Q28[sizeof Q]; memcpy(Q28, Q, sizeof Q); Q28[26] = 28;
    an = serve_dns_answer(Q28, sizeof Q28, (const uint8_t[]){ 192, 168, 4, 1 }, ans, sizeof ans);
    ok(an == 29 && ans[7] == 0 && ans[26] == 28, "dns AAAA: no answer record");
    char v[64]; serve_form_value("x=1&callsign=W1ABC%2FP+x&y=2", 28, "callsign", v, sizeof v); ok(!strcmp(v, "W1ABC/P x"), v);
    static const uint8_t PR[] = { 0x40, 0, 0, 0, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xf2, 0xb0, 0, 0, 0, 5, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0x10, 0, 0, 5, 'A', 'L', 'P', 'H', 'A', 1, 4, 2, 4, 11, 22 };
    char mac[18], ssid[33]; ok(serve_parse_probe_request(PR, sizeof PR, mac, ssid) && !strcmp(mac, "F2:B0:00:00:00:05") && !strcmp(ssid, "ALPHA"), "probe request");
    uint8_t BEACON[sizeof PR]; memcpy(BEACON, PR, sizeof PR); BEACON[0] = 0x80; ok(!serve_parse_probe_request(BEACON, sizeof BEACON, mac, ssid), "a beacon is not a probe");
    const char *req = "POST /find HTTP/1.1\r\nHost: x\r\nContent-Length: 14\r\n\r\ncallsign=W1ABC"; char m[8], p[128]; const char *body; size_t bl;
    ok(serve_parse_request(req, strlen(req), m, p, &body, &bl) && !strcmp(m, "POST") && !strcmp(p, "/find") && bl == 14 && serve_content_length(req, strlen(req)) == 14, "request parse");
    ok(!serve_parse_request("\x16\x03\x01", 3, m, p, &body, &bl), "not http");
    char row[160]; serve_near_row("10bda3b07fd8", "wifi-beacon", 3, 12345, "tag", -61, true, "HUNT-1,2", row, sizeof row);
    ok(!strcmp(row, "10bda3b07fd8,wifi-beacon,3,12345,tag,-61,HUNT-1 2\n"), row);
    serve_finds_row("u", "checkpoint", 0, 7, "W1ABC", "portal", row, sizeof row); ok(!strcmp(row, "u,checkpoint,0,7,W1ABC,portal\n"), row);
    printf("netserve: %d failed\n", fails);
    return fails ? 1 : 0;
}
