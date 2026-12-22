/* SPDX-License-Identifier: GPL-3.0-or-later
 * netfeat_test.c -- core/netpayload.c and core/netstealth.c against values from foxlib/netpayload.py and
 * netstealth.py (uid 10:bd:a3:b0:7f:d8, the bench C6), plus the section parser on a fox.json with both sections. */
#include "netcfg.h"
#include "netpayload.h"
#include "netstealth.h"
#include <stdio.h>
#include <string.h>
static int fails;
static void ok(int c, const char *what) { if (!c) { printf("FAIL %s\n", what); fails++; } }
static void hex(const uint8_t *b, int n, char *out) { for (int i = 0; i < n; i++) sprintf(out + 2 * i, "%02x", b[i]); out[2 * n] = 0; }
static const uint8_t UID[6] = { 0x10, 0xbd, 0xa3, 0xb0, 0x7f, 0xd8 };

int main(void) {
    uint8_t b[31]; char h[80], s[40]; int n;
    n = payload_encode_url("https://www.example.com/fox", b); hex(b, n, h); ok(!strcmp(h, "016578616d706c6500666f78"), "url www.example.com/fox");
    n = payload_encode_url("http://fox.radio/a?b", b); hex(b, n, h); ok(!strcmp(h, "02666f782e726164696f2f613f62"), "url fox.radio/a?b");
    ok(payload_encode_url("https://a-very-long-hostname.example.org/with/a/long/path", b) == 0, "url too long");
    ok(payload_encode_url("fox.example", b) == 0, "url no scheme");
    n = payload_eddystone_url_frame("https://www.example.com/fox", 0, b); hex(b, n, h); ok(!strcmp(h, "0303aafe1116aafe1000016578616d706c6500666f78"), "url frame");
    n = payload_eddystone_tlm_frame(3700, true, 21.5, 1234, 56.7, b); hex(b, n, h); ok(!strcmp(h, "0303aafe1116aafe20000e741580000004d200000237"), "tlm frame");
    n = payload_eddystone_tlm_frame(0, false, 0, 0, 0, b); hex(b, n, h); ok(!strcmp(h, "0303aafe1116aafe2000000080000000000000000000"), "tlm frame no temp");
    payload_morse_name("W1ABC", s); ok(!strcmp(s, ".-- .---- .- -... -.-."), s);
    payload_morse_name("KILO ZULU", s); ok(!strcmp(s, "-.- .. .-.. --- / --.. ..-"), s);
    payload_morse_name("ABCDEFGHIJKLMNOP", s); ok(!strcmp(s, ".- -... -.-. -.. . ..-. --."), s);
    payload_morse_name("", s); ok(!strcmp(s, "-"), "morse empty");

    stealth_rng_t r; stealth_rng_init(&r, UID, 6, 7);
    ok(stealth_rng_next(&r) == 35390091 && stealth_rng_next(&r) == 825597800 && stealth_rng_next(&r) == 2094448513, "rng(7) sequence");
    stealth_rng_init(&r, UID, 6, 7); ok(stealth_rng_below(&r, 10) == 0, "rng(7).below(10)");
    stealth_rng_init(&r, UID, 6, 0); ok(stealth_rng_below(&r, 5) == 3, "rng(0).below(5)");
    char m[18]; stealth_mac_for_cycle(UID, 6, 0, m); ok(!strcmp(m, "3E:76:0A:CE:32:11"), m);
    stealth_mac_for_cycle(UID, 6, 3, m); ok(!strcmp(m, "42:7A:CB:09:D4:CC"), m);
    ok(stealth_name_pick(UID, 6, 2, 4) == 0, "name pick cycle 2 of 4");
    int dw, ds; stealth_jitter(UID, 6, 5, 10, &dw, &ds); ok(dw == 2 && ds == -8, "jitter cycle 5");
    ok(stealth_channel_pick(UID, 6, 4, 3) == 2, "channel pick"); ok(stealth_probe_ssid_pick(UID, 6, 1, 3) == 1, "ssid pick");
    ok(stealth_mode_pick(UID, 6, 2, 3, true) == 2 && stealth_mode_pick(UID, 6, 4, 3, false) == 1, "mode pick");
    ok(stealth_power_pick(UID, 6, 3, 0, NET_WIFI_AP, 2, 13, 17) == 2, "power pick slot 0");      /* choices 2,5,7,8.5,11,13 */
    ok(stealth_power_pick(UID, 6, 3, 2, NET_WIFI_AP, 2, 13, 17) == 13, "power pick slot 2");

    /* the parser: a fox.json carrying both sections over wifi-beacon-like defaults */
    static const char *DEF = "{\"template\":\"ble-beacon\",\"board\":\"esp32c6-foxlibc\",\"net\":{\"kind\":\"ble\",\"name\":\"FOX\",\"uuid\":\"F0B0F0B0-0000-4000-8000-000000000001\",\"major\":1,\"minor\":1,\"signal_power_dbm\":-59,\"adv_min\":100,\"adv_max\":100,\"tx_power_dbm\":0,\"mac\":\"F2:B0:00:00:00:07\"},\"id\":{\"callmessage\":\"N0CALL\",\"use_callsign_as_name\":true},\"schedule\":{\"kind\":\"duty\",\"wake_s\":15,\"sleep_s\":5,\"sleep\":\"off\"},\"led\":{\"enabled\":true},\"fleet\":{}}";
    static const char *USR = "{\"schema\":1,\"template\":\"ble-beacon\",\"id\":{\"callmessage\":\"W1ABC FOX\"},"
        "\"payload\":{\"enabled\":true,\"kind\":\"rotate\",\"names\":[\"ALPHA\",\"BRAVO\"],\"code\":{\"major\":12,\"minor\":34},\"eddystone\":{\"url\":\"https://www.example.com/fox\",\"tlm\":true,\"tlm_data\":{\"count\":7}},\"interleave_ms\":500,\"bogus\":1},"
        "\"stealth\":{\"enabled\":true,\"rotate_mac\":\"per-cycle\",\"duty_jitter_s\":3,\"start\":{\"after_s\":10,\"at\":\"\"},\"decoys\":[\"D1\"],\"variable_power\":{\"min_dbm\":-6,\"max_dbm\":3,\"per\":\"slot\",\"slot_s\":5},\"modes\":[\"ble\",\"wifi-ap\"],\"shell_game\":{\"identities\":[{\"name\":\"A\",\"mac\":\"f2:00:00:00:00:0a\"},{\"name\":\"B\",\"mac\":null}],\"period_s\":1800,\"index\":1},\"ble_only\":false}}";
    static json_doc dd, du;
    int rd = json_parse(&dd, DEF, strlen(DEF)), ru = json_parse(&du, USR, strlen(USR)); ok(rd >= 0 && ru >= 0, "json parse");
    static net_cfg_t defs, cfg; cfg_report_t rep;
    ok(net_cfg_load_defaults(&defs, &dd, rd), "defaults load");
    net_cfg_apply_user(&cfg, &defs, &du, ru, "esp32c6-foxlibc", RADIO_WIFI24 | RADIO_BLE, NULL, &rep);
    ok(cfg.payload.enabled && cfg.payload.kind == PAYLOAD_ROTATE && cfg.payload.n_names == 2 && !strcmp(cfg.payload.names[1], "BRAVO"), "payload names");
    ok(cfg.payload.major == 12 && cfg.payload.minor == 34 && cfg.payload.tlm && cfg.payload.tlm_data.has_count && cfg.payload.tlm_data.count == 7 && cfg.payload.interleave_ms == 500, "payload fields");
    ok(!strcmp(cfg.payload.url, "https://www.example.com/fox"), "payload url");
    ok(cfg.stealth.enabled && cfg.stealth.rotate_mac == ROTATE_PER_CYCLE && cfg.stealth.duty_jitter_s == 3 && cfg.stealth.start_after_s == 10 && cfg.stealth.n_decoys == 1, "stealth fields");
    ok(cfg.stealth.vp && cfg.stealth.vp_min == -6 && cfg.stealth.vp_max == 3 && cfg.stealth.vp_slot && cfg.stealth.vp_slot_s == 5, "variable power");
    ok(cfg.stealth.n_modes == 2 && cfg.stealth.modes[0] == NET_BLE && cfg.stealth.modes[1] == NET_WIFI_AP, "modes");
    ok(cfg.stealth.sg && cfg.stealth.sg_n == 2 && cfg.stealth.sg_index == 1 && !strcmp(cfg.stealth.sg_ids[0].mac, "F2:00:00:00:00:0A") && !cfg.stealth.sg_ids[1].mac[0], "shell game");
    ok(stealth_shell_game_identity(&cfg, -1) == 1 && stealth_shell_game_identity(&cfg, 851213554) == (1 + 851213554 / 1800) % 2, "shell game identity");
    char st[256]; const char *word = cfg_report_status(&rep, st, sizeof st);
    ok(strstr(st, "payload.bogus") != NULL && !strstr(st, "not in this firmware"), word);    /* the unknown key is reported; the sections themselves are no longer partial */
    n = payload_ibeacon_frame(&cfg, b); ok(n == 27 && b[22] == 0 && b[23] == 12 && b[24] == 0 && b[25] == 34, "ibeacon major/minor from the code");
    char scratch[33]; ok(!strcmp(payload_name_for(&cfg, 3, "FOX", scratch), "BRAVO"), "name_for rotate");
    printf("netfeat: %d failed\n", fails);
    return fails ? 1 : 0;
}
