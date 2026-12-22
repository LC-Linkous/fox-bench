/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "netpayload.h"
#include <stdio.h>
#include <string.h>
#include "morse.h"

static const struct { const char *t; uint8_t c; } SCHEMES[] = { { "http://www.", 0 }, { "https://www.", 1 }, { "http://", 2 }, { "https://", 3 } };
static const struct { const char *t; uint8_t c; } CODES[] = { { ".com/", 0 }, { ".org/", 1 }, { ".edu/", 2 }, { ".net/", 3 }, { ".info/", 4 }, { ".biz/", 5 }, { ".gov/", 6 },
                                                             { ".com", 7 }, { ".org", 8 }, { ".edu", 9 }, { ".net", 10 }, { ".info", 11 }, { ".biz", 12 }, { ".gov", 13 } };

int payload_encode_url(const char *url, uint8_t out[18]) {
    int n = 0; const char *rest = NULL;
    for (unsigned i = 0; i < 4; i++) { size_t l = strlen(SCHEMES[i].t); if (!strncmp(url, SCHEMES[i].t, l)) { out[n++] = SCHEMES[i].c; rest = url + l; break; } }
    if (!rest) return 0;
    while (*rest) {
        bool hit = false;
        for (unsigned i = 0; i < 14; i++) { size_t l = strlen(CODES[i].t); if (!strncmp(rest, CODES[i].t, l)) { if (n >= 18) return 0; out[n++] = CODES[i].c; rest += l; hit = true; break; } }
        if (!hit) { if (n >= 18) return 0; out[n++] = (uint8_t)*rest++; }
    }
    return n > 18 ? 0 : n;    /* 1 scheme byte + 17 of URL */
}

static int eddystone_wrap(const uint8_t *svc, int sn, uint8_t out[31]) {
    uint8_t *p = out;
    *p++ = 3; *p++ = 0x03; *p++ = 0xAA; *p++ = 0xFE;                  /* complete list of 16-bit service UUIDs: Eddystone */
    *p++ = (uint8_t)(sn + 3); *p++ = 0x16; *p++ = 0xAA; *p++ = 0xFE;  /* service data */
    memcpy(p, svc, (size_t)sn); return 8 + sn;
}
int payload_eddystone_url_frame(const char *url, int tx_power_dbm, uint8_t out[31]) {
    uint8_t body[18]; int bn = payload_encode_url(url, body); if (!bn) return 0;
    uint8_t svc[20]; svc[0] = 0x10; svc[1] = (uint8_t)tx_power_dbm; memcpy(svc + 2, body, (size_t)bn);
    return eddystone_wrap(svc, bn + 2, out);
}
int payload_eddystone_tlm_frame(int batt_mv, bool have_temp, double temp_c, uint32_t adv_count, double uptime_s, uint8_t out[31]) {
    uint8_t svc[14]; unsigned temp = have_temp ? ((unsigned)(int)(temp_c * 256) & 0xFFFF) : 0x8000; uint32_t up = (uint32_t)(int64_t)(uptime_s * 10);
    svc[0] = 0x20; svc[1] = 0x00; svc[2] = (uint8_t)(batt_mv >> 8); svc[3] = (uint8_t)batt_mv; svc[4] = (uint8_t)(temp >> 8); svc[5] = (uint8_t)temp;
    svc[6] = (uint8_t)(adv_count >> 24); svc[7] = (uint8_t)(adv_count >> 16); svc[8] = (uint8_t)(adv_count >> 8); svc[9] = (uint8_t)adv_count;
    svc[10] = (uint8_t)(up >> 24); svc[11] = (uint8_t)(up >> 16); svc[12] = (uint8_t)(up >> 8); svc[13] = (uint8_t)up;
    return eddystone_wrap(svc, 14, out);
}

static int hexv(char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'A' && c <= 'F' ? c - 'A' + 10 : c >= 'a' && c <= 'f' ? c - 'a' + 10 : 0; }
int payload_ibeacon_frame(const net_cfg_t *c, uint8_t out[31]) {
    int major = c->net.major, minor = c->net.minor;
    if (c->payload.enabled && (c->payload.major || c->payload.minor)) { major = c->payload.major; minor = c->payload.minor; }
    uint8_t *p = out; *p++ = 26; *p++ = 0xFF; *p++ = 0x4C; *p++ = 0x00; *p++ = 0x02; *p++ = 0x15;
    const char *u = c->net.uuid; int n = 0;
    for (int i = 0; u[i] && n < 16; i++) { if (u[i] == '-') continue; *p++ = (uint8_t)(hexv(u[i]) << 4 | hexv(u[i + 1])); i++; n++; }
    while (n++ < 16) *p++ = 0;
    *p++ = (uint8_t)(major >> 8); *p++ = (uint8_t)major; *p++ = (uint8_t)(minor >> 8); *p++ = (uint8_t)minor;
    *p++ = (uint8_t)c->net.signal_power_dbm;
    return (int)(p - out);
}

void payload_morse_name(const char *word, char out[33]) {
    /* morse.encode: words split on single spaces, characters not in the table skipped, empty words dropped;
     * " / " between words, " " between characters; cut to 32 at a space */
    char s[256]; int n = 0; bool first_word = true;
    const char *p = word;
    while (*p) {
        const char *ws = p; while (*p && *p != ' ') p++;
        bool has = false; for (const char *q = ws; q < p; q++) if (morse_code(*q)) { has = true; break; }
        if (has) {
            if (!first_word) n += snprintf(s + n, sizeof s - (size_t)n, " / ");
            first_word = false; bool first_char = true;
            for (const char *q = ws; q < p; q++) { const char *code = morse_code(*q); if (!code) continue; n += snprintf(s + n, sizeof s - (size_t)n, "%s%s", first_char ? "" : " ", code); first_char = false; if (n > 200) break; }
        }
        if (*p == ' ') p++;
    }
    if (n > 32) { s[32] = 0; n = 32; while (n > 0 && s[n - 1] == ' ') s[--n] = 0; char *sp = strrchr(s, ' '); if (sp) *sp = 0; }
    if (!s[0]) strcpy(s, "-");
    strncpy(out, s, 32); out[32] = 0;
}

const char *payload_name_for(const net_cfg_t *c, int cycle, const char *base, char scratch[33]) {
    if (!c->payload.enabled) return base;
    if (c->payload.kind == PAYLOAD_ROTATE && c->payload.n_names) return c->payload.names[cycle % c->payload.n_names];
    if (c->payload.kind == PAYLOAD_MORSE && c->payload.morse_of[0]) { payload_morse_name(c->payload.morse_of, scratch); return scratch; }
    return base;
}
