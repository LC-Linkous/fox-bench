/* SPDX-License-Identifier: GPL-3.0-or-later
 * netfeat.c -- the four contest sections of fox.json (payload, checkpoint, sense, stealth), as netcfg.py's
 * _validate_feature reads them: the same keys, limits and reasons. A bad value falls back to the default with a report
 * line (rep != NULL); a trusted defaults document (rep == NULL) is read without checks. */
#include "netcfg.h"
#include <stdio.h>
#include <string.h>

static void scopy(char *dst, size_t n, const char *src) { if (!src) { dst[0] = 0; return; } strncpy(dst, src, n - 1); dst[n - 1] = 0; }
static bool is_bool(const json_doc *d, int k) { return k >= 0 && json_is(d, k, J_BOOL); }
static bool str_max(const json_doc *d, int k, size_t n) { const char *s = json_str(d, k); return s && strlen(s) <= n; }
static void bad(cfg_report_t *rep, const char *sec, const char *key, const char *why) {
    if (!rep) return;
    char k[64]; snprintf(k, sizeof k, "%s.%s", sec, key); cfg_report_bad(rep, k, why);
}
/* a list of 1..each-byte strings, at most n of them */
static bool names_ok(const json_doc *d, int k, int n, size_t each) {
    if (!json_is(d, k, J_ARR) || json_len(d, k) > n) return false;
    for (int m = json_at(d, k)->first; m >= 0; m = json_at(d, m)->next) { const char *s = json_str(d, m); if (!s || !*s || strlen(s) > each) return false; }
    return true;
}
static int names_copy(const json_doc *d, int k, char out[][NET_MAX_NAME + 1], int n) {
    int i = 0; for (int m = json_at(d, k)->first; m >= 0 && i < n; m = json_at(d, m)->next) scopy(out[i++], NET_MAX_NAME + 1, json_str(d, m)); return i;
}
static bool iso_or_empty(const char *v) {
    if (!v) return false;
    if (!*v) return true;
    if (strlen(v) < 19 || v[4] != '-' || v[7] != '-' || v[10] != 'T' || v[13] != ':' || v[16] != ':') return false;
    for (int i = 0; i < 19; i++) if (i != 4 && i != 7 && i != 10 && i != 13 && i != 16 && (v[i] < '0' || v[i] > '9')) return false;
    return true;
}

void net_feat_defaults(net_cfg_t *cfg) {
    memset(&cfg->payload, 0, sizeof cfg->payload); memset(&cfg->stealth, 0, sizeof cfg->stealth);
    memset(&cfg->checkpoint, 0, sizeof cfg->checkpoint); memset(&cfg->sense, 0, sizeof cfg->sense);
    cfg->payload.kind = PAYLOAD_STATIC; cfg->payload.interleave_ms = 1000;
    cfg->checkpoint.ask_callsign = cfg->checkpoint.captive_dns = cfg->checkpoint.log = true; strcpy(cfg->checkpoint.service_uuid, "F0B0F0B0-0000-4000-8000-0000000000C0");
    cfg->sense.slot_ms = 1000; strcpy(cfg->sense.tags.match, "HUNT-"); cfg->sense.tags.log = true; cfg->sense.tags.rssi_min = -80;
    cfg->sense.relay.then = RELAY_UP; cfg->sense.honeypot.log = true; cfg->sense.honeypot.window_s = 2;
    cfg->sense.crowd.max = 8; cfg->sense.crowd.quiet_s = 120; cfg->sense.crowd.rssi_min = -75;
}
static bool uuid_ok(const char *s) {
    static const int L[5] = { 8, 4, 4, 4, 12 }; if (!s) return false;
    int part = 0, n = 0;
    for (const char *p = s;; p++) {
        if (*p == '-' || !*p) { if (part > 4 || n != L[part]) return false; part++; n = 0; if (!*p) break; continue; }
        if (!((*p >= '0' && *p <= '9') || (*p >= 'a' && *p <= 'f') || (*p >= 'A' && *p <= 'F'))) return false;
        n++;
    }
    return part == 5;
}
static void bool_field(const json_doc *d, int obj, const char *key, bool *out, cfg_report_t *rep, const char *sec, const char *path) {
    int k = json_get(d, obj, key); if (k < 0) return;
    if (is_bool(d, k)) *out = json_bool(d, k, *out); else bad(rep, sec, path, "bool");
}
static void int_field(const json_doc *d, int obj, const char *key, int lo, int hi, int *out, cfg_report_t *rep, const char *sec, const char *path, const char *why) {
    int k = json_get(d, obj, key); if (k < 0) return;
    int v = json_int(d, k, lo - 1); if (json_is_int(d, k) && v >= lo && v <= hi) *out = v; else bad(rep, sec, path, why);
}
static void str_field(const json_doc *d, int obj, const char *key, size_t max, char *out, size_t cap, cfg_report_t *rep, const char *sec, const char *path, const char *why) {
    int k = json_get(d, obj, key); if (k < 0) return;
    if (str_max(d, k, max)) scopy(out, cap, json_str(d, k)); else bad(rep, sec, path, why);
}
static void unknown_keys(const json_doc *d, int u, const char *const *known, cfg_report_t *rep, const char *sec) {
    for (int m = json_at(d, u)->first; m >= 0; m = json_at(d, m)->next) {
        const char *key = json_key(d, m); int i; for (i = 0; known[i]; i++) if (!strcmp(key, known[i])) break;
        if (!known[i]) bad(rep, sec, key, "unknown");
    }
}

static void parse_checkpoint(net_cfg_t *cfg, const json_doc *d, int u, unsigned radios, cfg_report_t *rep) {
    const char *S = "checkpoint"; int k;
    bool_field(d, u, "enabled", &cfg->checkpoint.enabled, rep, S, "enabled");
    if ((k = json_get(d, u, "stop_at")) >= 0) { const char *v = json_str(d, k); if (iso_or_empty(v) && strlen(v) < sizeof cfg->checkpoint.stop_at) scopy(cfg->checkpoint.stop_at, sizeof cfg->checkpoint.stop_at, v); else bad(rep, S, "stop_at", "YYYY-MM-DDTHH:MM:SS[zone] or empty"); }
    int po = json_get(d, u, "portal");
    if (po >= 0) {
        if (!json_is(d, po, J_OBJ)) bad(rep, S, "portal", "object");
        else {
            bool_field(d, po, "enabled", &cfg->checkpoint.portal, rep, S, "portal.enabled");
            str_field(d, po, "title", 40, cfg->checkpoint.title, sizeof cfg->checkpoint.title, rep, S, "portal.title", "<= 40 bytes");
            str_field(d, po, "body", NET_MAX_BODY, cfg->checkpoint.body, sizeof cfg->checkpoint.body, rep, S, "portal.body", "<= 512 bytes");
            str_field(d, po, "code", 16, cfg->checkpoint.code, sizeof cfg->checkpoint.code, rep, S, "portal.code", "<= 16 chars");
            bool_field(d, po, "ask_callsign", &cfg->checkpoint.ask_callsign, rep, S, "portal.ask_callsign");
            bool_field(d, po, "captive_dns", &cfg->checkpoint.captive_dns, rep, S, "portal.captive_dns");
            bool_field(d, po, "log", &cfg->checkpoint.log, rep, S, "portal.log");
        }
    }
    int bl = json_get(d, u, "ble");
    if (bl >= 0) {
        if (!json_is(d, bl, J_OBJ)) bad(rep, S, "ble", "object");
        else {
            bool_field(d, bl, "enabled", &cfg->checkpoint.ble, rep, S, "ble.enabled");
            if ((k = json_get(d, bl, "service_uuid")) >= 0) { if (uuid_ok(json_str(d, k))) scopy(cfg->checkpoint.service_uuid, sizeof cfg->checkpoint.service_uuid, json_str(d, k)); else bad(rep, S, "ble.service_uuid", "8-4-4-4-12 hex"); }
            str_field(d, bl, "code", 16, cfg->checkpoint.ble_code, sizeof cfg->checkpoint.ble_code, rep, S, "ble.code", "<= 16 chars");
        }
    }
    if (cfg->checkpoint.portal && radios != RADIO_UNKNOWN && !(radios & RADIO_WIFI24)) { bad(rep, S, "portal.enabled", "no Wi-Fi radio"); cfg->checkpoint.portal = false; }
    static const char *const known[] = { "enabled", "portal", "ble", "stop_at", NULL }; unknown_keys(d, u, known, rep, S);
}

static void parse_sense(net_cfg_t *cfg, const json_doc *d, int u, unsigned radios, cfg_report_t *rep) {
    const char *S = "sense"; int k, o;
    bool_field(d, u, "enabled", &cfg->sense.enabled, rep, S, "enabled");
    int_field(d, u, "slot_ms", 200, 5000, &cfg->sense.slot_ms, rep, S, "slot_ms", "200-5000 ms");
    if ((o = json_get(d, u, "tags")) >= 0) {
        if (!json_is(d, o, J_OBJ)) bad(rep, S, "tags", "object");
        else {
            bool_field(d, o, "enabled", &cfg->sense.tags.enabled, rep, S, "tags.enabled");
            if ((k = json_get(d, o, "match")) >= 0) { const char *v = json_str(d, k); if (v && *v && strlen(v) <= 16) scopy(cfg->sense.tags.match, sizeof cfg->sense.tags.match, v); else bad(rep, S, "tags.match", "1-16 bytes"); }
            bool_field(d, o, "log", &cfg->sense.tags.log, rep, S, "tags.log");
            int_field(d, o, "rssi_min", -100, 0, &cfg->sense.tags.rssi_min, rep, S, "tags.rssi_min", "-100-0");
        }
    }
    if ((o = json_get(d, u, "relay")) >= 0) {
        if (!json_is(d, o, J_OBJ)) bad(rep, S, "relay", "object");
        else {
            bool_field(d, o, "enabled", &cfg->sense.relay.enabled, rep, S, "relay.enabled");
            str_field(d, o, "wait_for", NET_MAX_NAME, cfg->sense.relay.wait_for, sizeof cfg->sense.relay.wait_for, rep, S, "relay.wait_for", "<= 32 bytes");
            if ((k = json_get(d, o, "then")) >= 0) {
                const char *v = json_str(d, k);
                if (v && !strcmp(v, "up")) cfg->sense.relay.then = RELAY_UP; else if (v && !strcmp(v, "down")) cfg->sense.relay.then = RELAY_DOWN;
                else if (v && !strcmp(v, "toggle")) cfg->sense.relay.then = RELAY_TOGGLE; else bad(rep, S, "relay.then", "up|down|toggle");
            }
        }
    }
    if ((o = json_get(d, u, "honeypot")) >= 0) {
        if (!json_is(d, o, J_OBJ)) bad(rep, S, "honeypot", "object");
        else {
            bool_field(d, o, "enabled", &cfg->sense.honeypot.enabled, rep, S, "honeypot.enabled");
            bool_field(d, o, "log", &cfg->sense.honeypot.log, rep, S, "honeypot.log");
            bool_field(d, o, "probes", &cfg->sense.honeypot.probes, rep, S, "honeypot.probes");
            int_field(d, o, "window_s", 1, 10, &cfg->sense.honeypot.window_s, rep, S, "honeypot.window_s", "1-10 s");
        }
    }
    if ((o = json_get(d, u, "crowd")) >= 0) {
        if (!json_is(d, o, J_OBJ)) bad(rep, S, "crowd", "object");
        else {
            bool_field(d, o, "enabled", &cfg->sense.crowd.enabled, rep, S, "crowd.enabled");
            int_field(d, o, "max", 1, 100, &cfg->sense.crowd.max, rep, S, "crowd.max", "1-100");
            int_field(d, o, "quiet_s", 10, 3600, &cfg->sense.crowd.quiet_s, rep, S, "crowd.quiet_s", "10-3600 s");
            int_field(d, o, "rssi_min", -100, 0, &cfg->sense.crowd.rssi_min, rep, S, "crowd.rssi_min", "-100-0");
        }
    }
    if (cfg->sense.relay.enabled && !cfg->sense.relay.wait_for[0]) { bad(rep, S, "relay.wait_for", "relay needs a network name"); cfg->sense.relay.enabled = false; }
    if (radios != RADIO_UNKNOWN) {
        if (cfg->sense.tags.enabled && !(radios & RADIO_BLE)) { bad(rep, S, "tags.enabled", "no BLE radio"); cfg->sense.tags.enabled = false; }
        if (cfg->sense.crowd.enabled && !(radios & RADIO_BLE)) { bad(rep, S, "crowd.enabled", "no BLE radio"); cfg->sense.crowd.enabled = false; }
        if (cfg->sense.relay.enabled && !(radios & RADIO_WIFI24)) { bad(rep, S, "relay.enabled", "no Wi-Fi radio"); cfg->sense.relay.enabled = false; }
        if (cfg->sense.honeypot.enabled && !(radios & RADIO_WIFI24)) { bad(rep, S, "honeypot.enabled", "no Wi-Fi radio"); cfg->sense.honeypot.enabled = false; }
    }
    static const char *const known[] = { "enabled", "slot_ms", "tags", "relay", "honeypot", "crowd", NULL }; unknown_keys(d, u, known, rep, S);
}

static const double WIFI_STEPS[] = { 2, 5, 7, 8.5, 11, 13, 15, 17, 18.5, 19, 19.5 }, BLE_STEPS[] = { -12, -9, -6, -3, 0, 3, 6, 9 };
static bool is_step(double v, net_kind_t kind) {
    const double *st = kind == NET_BLE ? BLE_STEPS : WIFI_STEPS; int n = kind == NET_BLE ? 8 : 11;
    for (int i = 0; i < n; i++) if (st[i] == v) return true;
    return false;
}

static void parse_payload(net_cfg_t *cfg, const json_doc *d, int u, cfg_report_t *rep) {
    int k; const char *S = "payload";
    if ((k = json_get(d, u, "enabled")) >= 0) { if (is_bool(d, k)) cfg->payload.enabled = json_bool(d, k, false); else bad(rep, S, "enabled", "bool"); }
    if ((k = json_get(d, u, "kind")) >= 0) {
        const char *v = json_str(d, k);
        if (v && !strcmp(v, "static")) cfg->payload.kind = PAYLOAD_STATIC; else if (v && !strcmp(v, "rotate")) cfg->payload.kind = PAYLOAD_ROTATE;
        else if (v && !strcmp(v, "morse-name")) cfg->payload.kind = PAYLOAD_MORSE; else bad(rep, S, "kind", "static|rotate|morse-name");
    }
    if ((k = json_get(d, u, "names")) >= 0) { if (names_ok(d, k, NET_MAX_NAMES, NET_MAX_NAME)) cfg->payload.n_names = names_copy(d, k, cfg->payload.names, NET_MAX_NAMES); else bad(rep, S, "names", "up to 16 names of 1-32 bytes"); }
    if ((k = json_get(d, u, "morse_of")) >= 0) { if (str_max(d, k, 16)) scopy(cfg->payload.morse_of, sizeof cfg->payload.morse_of, json_str(d, k)); else bad(rep, S, "morse_of", "<= 16 chars"); }
    int c = json_get(d, u, "code");
    if (c >= 0) {
        if (!json_is(d, c, J_OBJ)) bad(rep, S, "code", "object");
        else {
            if ((k = json_get(d, c, "major")) >= 0) { int v = json_int(d, k, -1); if (json_is_int(d, k) && v >= 0 && v <= 65535) cfg->payload.major = v; else bad(rep, S, "code.major", "0-65535"); }
            if ((k = json_get(d, c, "minor")) >= 0) { int v = json_int(d, k, -1); if (json_is_int(d, k) && v >= 0 && v <= 65535) cfg->payload.minor = v; else bad(rep, S, "code.minor", "0-65535"); }
        }
    }
    int e = json_get(d, u, "eddystone");
    if (e >= 0) {
        if (!json_is(d, e, J_OBJ)) bad(rep, S, "eddystone", "object");
        else {
            if ((k = json_get(d, e, "url")) >= 0) {
                const char *v = json_str(d, k);
                if (v && strlen(v) <= NET_MAX_URL && (!*v || !strncmp(v, "http://", 7) || !strncmp(v, "https://", 8))) scopy(cfg->payload.url, sizeof cfg->payload.url, v);
                else bad(rep, S, "eddystone.url", "must start with http:// or https:// (a missing ':' or '/' is the usual slip), <= 64 chars");
            }
            if ((k = json_get(d, e, "tlm")) >= 0) { if (is_bool(d, k)) cfg->payload.tlm = json_bool(d, k, false); else bad(rep, S, "eddystone.tlm", "bool"); }
            if ((k = json_get(d, e, "tlm_data")) >= 0) {
                bool ok = json_is(d, k, J_OBJ);
                if (ok) for (int m = json_at(d, k)->first; m >= 0; m = json_at(d, m)->next) {
                    const char *key = json_key(d, m); double v = json_num(d, m, 1e18);
                    if (!json_is_num(d, m)) { ok = false; break; }
                    if (!strcmp(key, "batt_mv") && v >= 0 && v <= 65535) { cfg->payload.tlm_data.has_batt = true; cfg->payload.tlm_data.batt_mv = (int)v; }
                    else if (!strcmp(key, "temp_c") && v >= -128 && v <= 127) { cfg->payload.tlm_data.has_temp = true; cfg->payload.tlm_data.temp_c = v; }
                    else if (!strcmp(key, "count") && v >= 0 && v <= 4294967295.0) { cfg->payload.tlm_data.has_count = true; cfg->payload.tlm_data.count = (uint32_t)v; }
                    else if (!strcmp(key, "uptime_s") && v >= 0 && v <= 4294967295.0) { cfg->payload.tlm_data.has_uptime = true; cfg->payload.tlm_data.uptime_s = v; }
                    else { ok = false; break; }
                }
                if (!ok) { memset(&cfg->payload.tlm_data, 0, sizeof cfg->payload.tlm_data); bad(rep, S, "eddystone.tlm_data", "batt_mv 0-65535, temp_c -128-127, count / uptime_s unsigned 32-bit"); }
            }
        }
    }
    int sp = json_get(d, u, "split");
    if (sp >= 0) {
        if (!json_is(d, sp, J_OBJ)) bad(rep, S, "split", "object");
        else {
            if ((k = json_get(d, sp, "wifi")) >= 0) { if (str_max(d, k, NET_MAX_NAME)) scopy(cfg->payload.split_wifi, sizeof cfg->payload.split_wifi, json_str(d, k)); else bad(rep, S, "split.wifi", "<= 32 bytes"); }
            if ((k = json_get(d, sp, "ble")) >= 0) { if (str_max(d, k, 29)) scopy(cfg->payload.split_ble, sizeof cfg->payload.split_ble, json_str(d, k)); else bad(rep, S, "split.ble", "<= 29 bytes"); }
        }
    }
    if ((k = json_get(d, u, "interleave_ms")) >= 0) { int v = json_int(d, k, -1); if (json_is_int(d, k) && v >= 100 && v <= 10000) cfg->payload.interleave_ms = v; else bad(rep, S, "interleave_ms", "100-10000 ms"); }
    if (cfg->payload.kind == PAYLOAD_ROTATE && !cfg->payload.n_names) { bad(rep, S, "names", "rotate needs at least one name"); cfg->payload.kind = PAYLOAD_STATIC; }
    static const char *const known[] = { "enabled", "kind", "names", "morse_of", "code", "eddystone", "split", "interleave_ms", NULL };
    for (int m = json_at(d, u)->first; m >= 0; m = json_at(d, m)->next) {
        const char *key = json_key(d, m); int i; for (i = 0; known[i]; i++) if (!strcmp(key, known[i])) break;
        if (!known[i]) bad(rep, S, key, "unknown");
    }
}

static void parse_stealth(net_cfg_t *cfg, const json_doc *d, int u, unsigned radios, cfg_report_t *rep) {
    int k; const char *S = "stealth";
    if ((k = json_get(d, u, "enabled")) >= 0) { if (is_bool(d, k)) cfg->stealth.enabled = json_bool(d, k, false); else bad(rep, S, "enabled", "bool"); }
    if ((k = json_get(d, u, "modes")) >= 0) {
        net_kind_t ks[3]; int n = 0; bool ok = json_is(d, k, J_ARR) && json_len(d, k) != 1 && json_len(d, k) <= 3;
        if (ok) for (int m = json_at(d, k)->first; m >= 0; m = json_at(d, m)->next) {
            const char *v = json_str(d, m); net_kind_t kk;
            if (v && !strcmp(v, "wifi-ap")) kk = NET_WIFI_AP; else if (v && !strcmp(v, "wifi-probe")) kk = NET_WIFI_PROBE; else if (v && !strcmp(v, "ble")) kk = NET_BLE; else { ok = false; break; }
            for (int i = 0; i < n; i++) if (ks[i] == kk) ok = false;
            if (radios != RADIO_UNKNOWN && ((kk == NET_BLE && !(radios & RADIO_BLE)) || (kk != NET_BLE && !(radios & RADIO_WIFI24)))) ok = false;
            if (!ok) break;
            ks[n++] = kk;
        }
        if (ok) { memcpy(cfg->stealth.modes, ks, sizeof ks); cfg->stealth.n_modes = n; } else bad(rep, S, "modes", "[] or 2-3 distinct kinds of wifi-ap | wifi-probe | ble this hardware has");
    }
    if ((k = json_get(d, u, "modes_random")) >= 0) { if (is_bool(d, k)) cfg->stealth.modes_random = json_bool(d, k, false); else bad(rep, S, "modes_random", "bool"); }
    if ((k = json_get(d, u, "shell_game")) >= 0) {
        bool ok = true;
        if (json_is_null(d, k)) cfg->stealth.sg = false;
        else if (!json_is(d, k, J_OBJ) || json_len(d, k) != 3) ok = false;
        else {
            int ids = json_get(d, k, "identities"), per = json_get(d, k, "period_s"), idx = json_get(d, k, "index");
            int n = ids >= 0 && json_is(d, ids, J_ARR) ? json_len(d, ids) : 0;
            ok = n >= 2 && n <= NET_MAX_IDENTITIES && json_is_int(d, per) && json_int(d, per, 0) >= 60 && json_int(d, per, 0) <= 86400 && json_is_int(d, idx) && json_int(d, idx, -1) >= 0 && json_int(d, idx, -1) < n;
            int i = 0;
            if (ok) for (int m = json_at(d, ids)->first; m >= 0; m = json_at(d, m)->next, i++) {
                int nm = json_get(d, m, "name"), mc = json_get(d, m, "mac"); const char *name = json_str(d, nm); uint8_t six[6];
                if (!json_is(d, m, J_OBJ) || json_len(d, m) != 2 || !name || !*name || strlen(name) > NET_MAX_NAME || mc < 0 || !(json_is_null(d, mc) || (json_str(d, mc) && net_parse_mac(json_str(d, mc), six)))) { ok = false; break; }
                scopy(cfg->stealth.sg_ids[i].name, sizeof cfg->stealth.sg_ids[i].name, name);
                if (json_is_null(d, mc)) cfg->stealth.sg_ids[i].mac[0] = 0; else { scopy(cfg->stealth.sg_ids[i].mac, sizeof cfg->stealth.sg_ids[i].mac, json_str(d, mc)); for (char *p = cfg->stealth.sg_ids[i].mac; *p; p++) if (*p >= 'a' && *p <= 'f') *p -= 32; else if (*p == '-') *p = ':'; }
            }
            if (ok) { cfg->stealth.sg = true; cfg->stealth.sg_n = n; cfg->stealth.sg_period_s = json_int(d, per, 0); cfg->stealth.sg_index = json_int(d, idx, 0); }
        }
        if (!ok) { cfg->stealth.sg = false; bad(rep, S, "shell_game", "null or {identities: 2-8 of {name 1-32 B, mac}, period_s 60-86400, index < n}"); }
    }
    if ((k = json_get(d, u, "variable_power")) >= 0) {
        bool ok = true;
        if (json_is_null(d, k)) cfg->stealth.vp = false;
        else if (!json_is(d, k, J_OBJ) || json_len(d, k) != 4) ok = false;
        else {
            int mn = json_get(d, k, "min_dbm"), mx = json_get(d, k, "max_dbm"), per = json_get(d, k, "per"), sl = json_get(d, k, "slot_s");
            const char *p = json_str(d, per);
            ok = json_is_num(d, mn) && json_is_num(d, mx) && is_step(json_num(d, mn, 0), cfg->net.kind) && is_step(json_num(d, mx, 0), cfg->net.kind) && json_num(d, mn, 0) < json_num(d, mx, 0)
                 && p && (!strcmp(p, "wake") || !strcmp(p, "slot")) && json_is_int(d, sl) && json_int(d, sl, 0) >= 2 && json_int(d, sl, 0) <= 600;
            if (ok) { cfg->stealth.vp = true; cfg->stealth.vp_min = json_num(d, mn, 0); cfg->stealth.vp_max = json_num(d, mx, 0); cfg->stealth.vp_slot = !strcmp(p, "slot"); cfg->stealth.vp_slot_s = json_int(d, sl, 0); }
        }
        if (!ok) { cfg->stealth.vp = false; bad(rep, S, "variable_power", "null or {min_dbm, max_dbm (power steps, min < max), per: wake|slot, slot_s 2-600}"); }
    }
    if ((k = json_get(d, u, "rotate_mac")) >= 0) {
        const char *v = json_str(d, k);
        if (json_is(d, k, J_BOOL) && !json_bool(d, k, true)) cfg->stealth.rotate_mac = ROTATE_OFF; else if (v && !strcmp(v, "per-cycle")) cfg->stealth.rotate_mac = ROTATE_PER_CYCLE;
        else if (v && !strcmp(v, "per-boot")) cfg->stealth.rotate_mac = ROTATE_PER_BOOT; else bad(rep, S, "rotate_mac", "false|per-cycle|per-boot");
    }
    if ((k = json_get(d, u, "rotate_name")) >= 0) { if (is_bool(d, k)) cfg->stealth.rotate_name = json_bool(d, k, false); else bad(rep, S, "rotate_name", "bool"); }
    if ((k = json_get(d, u, "duty_jitter_s")) >= 0) { int v = json_int(d, k, -1); if (json_is_int(d, k) && v >= 0 && v <= 300) cfg->stealth.duty_jitter_s = v; else bad(rep, S, "duty_jitter_s", "0-300 s"); }
    int st = json_get(d, u, "start");
    if (st >= 0) {
        if (!json_is(d, st, J_OBJ)) bad(rep, S, "start", "object");
        else {
            if ((k = json_get(d, st, "after_s")) >= 0) { int v = json_int(d, k, -1); if (json_is_int(d, k) && v >= 0 && v <= 86400) cfg->stealth.start_after_s = v; else bad(rep, S, "start.after_s", "0-86400 s"); }
            if ((k = json_get(d, st, "at")) >= 0) { const char *v = json_str(d, k); if (iso_or_empty(v) && strlen(v) < sizeof cfg->stealth.start_at) scopy(cfg->stealth.start_at, sizeof cfg->stealth.start_at, v); else bad(rep, S, "start.at", "YYYY-MM-DDTHH:MM:SS[zone] or empty"); }
        }
    }
    if ((k = json_get(d, u, "decoys")) >= 0) { if (names_ok(d, k, NET_MAX_DECOYS, NET_MAX_NAME)) cfg->stealth.n_decoys = names_copy(d, k, cfg->stealth.decoys, NET_MAX_DECOYS); else bad(rep, S, "decoys", "up to 4 names of 1-32 bytes"); }
    if ((k = json_get(d, u, "ble_only")) >= 0) { if (is_bool(d, k)) cfg->stealth.ble_only = json_bool(d, k, false); else bad(rep, S, "ble_only", "bool"); }
    if (cfg->stealth.ble_only && radios != RADIO_UNKNOWN && !(radios & RADIO_BLE)) { bad(rep, S, "ble_only", "no BLE radio"); cfg->stealth.ble_only = false; }
    static const char *const known[] = { "enabled", "rotate_mac", "rotate_name", "duty_jitter_s", "start", "decoys", "ble_only", "variable_power", "modes", "modes_random", "shell_game", NULL };
    for (int m = json_at(d, u)->first; m >= 0; m = json_at(d, m)->next) {
        const char *key = json_key(d, m); int i; for (i = 0; known[i]; i++) if (!strcmp(key, known[i])) break;
        if (!known[i]) bad(rep, S, key, "unknown");
    }
}

void net_feat_parse(net_cfg_t *cfg, const json_doc *d, int u, const char *sec, unsigned radios, cfg_report_t *rep) {
    if (!strcmp(sec, "payload")) parse_payload(cfg, d, u, rep);
    else if (!strcmp(sec, "checkpoint")) parse_checkpoint(cfg, d, u, radios, rep);
    else if (!strcmp(sec, "sense")) parse_sense(cfg, d, u, radios, rep);
    else parse_stealth(cfg, d, u, radios, rep);
}
