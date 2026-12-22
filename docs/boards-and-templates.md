# Boards and templates — what runs where

One page answering "can this board do that?": the boards, the templates
(a fox's *behaviour*), what each template transmits (its *payload*), and
the contest features of the network foxes, each against the boards. It is
read off the catalog — `hardware/*.json` (the radios a board has),
`boards/*.json` (target = hardware + firmware family + status),
`firmware/templates/<id>/template.json` (`families`, `radios`,
`sections`, `boards_tested`) and each template's `defaults/<target>.json`
(a template is offered to a target only when it has defaults for it) — and
from `docs/hardware-log.md` for what has actually run. When the two
disagree, the catalog is right and this page is behind; `tools/check_catalog.py`
and `tools/bench_queue.py` are the lints, this is the reading.

Dated 2026-12-22 (page 0.18.41, foxlib 1.11.4, foxlib-c 0.1.18).

## 1. The boards

| board | MCU | radios on the board | targets (family) | status |
|---|---|---|---|---|
| Seeed XIAO ESP32-C3 **+ NiceRF SA868** | ESP32-C3 | FM 2 m / 70 cm through the module (the chip's own Wi-Fi/BLE unused) | `seeed_xiao_esp32c3` (foxlib) | stable — all seven FM templates on the air (2026-10) |
| AI6YM PicoFox rev 2/3 | RP2040 + SI5351 | FM 2 m | `picofox-vendor` (drive), `picofox-foxlibc` (foxlib-c) | stable — both firmwares on the air on a rev 3 (2026-10) |
| Seeed XIAO ESP32-C3 (bare) | ESP32-C3 | Wi-Fi 2.4, BLE | `esp32c3` (foxlib, **BLE only**), `esp32c3-foxlibc` (foxlib-c) | foxlib stable for BLE — the CircuitPython core hard-faults with a Wi-Fi AP running (`boards/esp32c3.json`); foxlib-c experimental — `wifi-beacon` on the air (2026-12) |
| Seeed XIAO ESP32C6 | ESP32-C6 | Wi-Fi 2.4, BLE, 802.15.4 (unused) | `esp32c6` (foxlib), `esp32c6-foxlibc` (foxlib-c) | foxlib stable — all five network templates (2026-11); foxlib-c experimental — `wifi-beacon` on the air (2026-12) |
| Seeed XIAO ESP32C5 | ESP32-C5 | Wi-Fi 2.4 **and 5 GHz**, BLE, 802.15.4 (unused) | `esp32c5` (foxlib), `esp32c5-foxlibc` (foxlib-c) | foxlib stable — all five (2026-11); 5 GHz receive seen, a 5 GHz AP waits for a CircuitPython newer than 10.3.2; foxlib-c experimental — `wifi-beacon` on the air on the ESP-IDF 5.5 image (2026-12-22) |
| Seeed XIAO ESP32S3 (Sense) | ESP32-S3 | Wi-Fi 2.4, BLE | `esp32s3` (foxlib), `esp32s3-foxlibc` (foxlib-c) | foxlib stable — all five (2026-11); foxlib-c experimental — `wifi-beacon` on the air (2026-12) |
| Waveshare ESP32-S3-Nano | ESP32-S3 | Wi-Fi 2.4, BLE | `esp32s3` (variant) | described from the Arduino Nano ESP32 build; nothing run |
| Seeed XIAO nRF52840 / Sense | nRF52840 | BLE | `nrf52840` (foxlib) | stable — the two BLE templates (2026-11) |
| Arduino Nano 33 BLE | nRF52840 | BLE | `nrf52840` (variant) | described; CircuitPython needs `bossac`; nothing run |

Families, in one line each (`README.md` has the table): **foxlib** is
CircuitPython on the board with our library and a template's `code.py`
deployed over the REPL; **foxlib-c** is our C firmware, flashed whole (a
UF2 on the PicoFox, a `.bin` at `0x0` on an ESP32) and configured by
`fox.json` over its drive or serial console; **drive** is the PicoFox
vendor's own firmware, driven by the files the page writes to its drive.

## 2. Behaviours: template × board

Two contracts. The **FM templates** key a radio module and play audio; the
**network templates** put a Wi-Fi or BLE name on the air on a duty cycle.
A cell says what the catalog offers; **bold** means a hardware-log row
backs it on that target, *(silent)* means the firmware accepts the template
and reports `not in this firmware` in its banner — the fox boots and stays
quiet.

### FM foxes

| template | what it does | C3 + SA868 (`seeed_xiao_esp32c3`) | PicoFox, fox-bench firmware (`picofox-foxlibc`) | PicoFox, vendor firmware (`picofox-vendor`) |
|---|---|---|---|---|
| `morse-songs` | Morse ID, then songs from a playlist, on a fixed schedule | **yes** | **yes** | — (the vendor's `picofox` template covers ID + songs on a duty cycle) |
| `morse-sstv` | Morse ID, then an SSTV image (Robot36 and others) from `images.bin` | **yes** | **yes** | — |
| `morse-qrss` | slow Morse ID only, for a waterfall | **yes** | yes | — |
| `popcorn` | short random bursts of ID / song on a popcorn schedule | **yes** | yes | — |
| `resurrection` | silent for a long sleep, then back on a schedule | **yes** | yes | — |
| `freq-rotator` | ID and songs, moving through a list of frequencies (with an optional QSY announcement) | **yes** | yes | — |
| `composite` *(experimental)* | any payload × any plan × any schedule from `fox.json` | **yes** | yes | — |
| `picofox` | the vendor firmware's own cycle: ID + songs or ID only, on a duty cycle, from `settings.txt` and `.wav` files | — | — | **yes** |

The PicoFox rows under fox-bench firmware other than `morse-songs` and
`morse-sstv` are offered and simulated but have no bench row yet
(`tools/bench_queue.py` lists them as the PicoFox re-run).

### Network foxes

| template | radio | what it does | C3 bare, CircuitPython (`esp32c3`) | C6 (`esp32c6`) | C5 (`esp32c5`) | S3 (`esp32s3`) | nRF52840 (`nrf52840`) | C3 / C6 / S3, fox-bench firmware (`*-foxlibc`) | C5, fox-bench firmware (`esp32c5-foxlibc`) |
|---|---|---|---|---|---|---|---|---|---|
| `wifi-beacon` | Wi-Fi 2.4 (5 GHz on the C5) | an access point with the callsign or a chosen name as the SSID, a chosen MAC | — (BLE only) | **yes** | **yes** | **yes** | — | **yes** | **yes** |
| `wifi-probe` | Wi-Fi 2.4 | a station probing for chosen SSIDs, so a sniffer sees the name and MAC | — | **yes** | **yes** | **yes** | — | **yes** on the C6; built on the C3/S3 | yes (0.1.19, not yet run) |
| `ble-beacon` | BLE | an advertiser with the callsign or a chosen name as the device name | **yes** | **yes** | **yes** | **yes** | **yes** | **yes** | **yes** |
| `puzzle-beacon` | BLE | `ble-beacon` with the payload section on: rotating names, iBeacon codes, Eddystone frames | **yes** | **yes** | **yes** | **yes** | **yes** | yes (0.1.23, not yet run) | yes (0.1.23, not yet run) |
| `checkpoint` | Wi-Fi 2.4 | an open access point serving a sign-in page with a code, keeping a find log | — | **yes** | **yes** | **yes** | — | yes (0.1.24, not yet run) | yes (0.1.24, not yet run) |

## 3. Payloads: what a fox transmits, per board

The FM templates choose a payload kind on the Payload tab; the network
templates carry theirs in the `payload` section (phase B of
`docs/network-fox-payloads-plan.md`).

| payload | needs | boards |
|---|---|---|
| Morse ID (`none`), including QRSS speeds | an FM module | C3 + SA868, PicoFox (both firmwares) |
| songs (`songs`: a playlist, articulation, skip on low battery) | an FM module | C3 + SA868, PicoFox (both firmwares; the vendor firmware plays its `.wav` files) |
| SSTV images (`sstv`: `images.bin`, Robot36 grey and colour modes) | an FM module, 8 kHz audio | C3 + SA868, PicoFox fox-bench firmware |
| a static name on the air | any network radio | every network target |
| rotating names, the Morse of a word as the name | any network radio | every foxlib network target; accepted, not run, on foxlib-c |
| iBeacon major/minor as a code, Eddystone-URL / -TLM frames, interleaved | BLE | `esp32c3`, `esp32c6`, `esp32c5`, `esp32s3`, `nrf52840` |
| a split clue (half on Wi-Fi, half on BLE) | Wi-Fi **and** BLE | `esp32c6`, `esp32c5`, `esp32s3` |
| a sign-in page with a code and a find log (`checkpoint.portal`) | Wi-Fi | `esp32c6`, `esp32c5`, `esp32s3` (the `checkpoint` template) |
| a connectable BLE service with a code (`checkpoint.ble`) | BLE | the ESP32 targets (runbook step 25), CircuitPython and C (0.1.24); no bench row yet |

## 4. Contest features: what each board can be asked to do

The `stealth` and `sense` sections of a network fox (phases C, E′, G, H of
the plan), on the Payload tab. The page offers each knob only when the
board's radios allow it (`js/ui/net.js`, `js/model/netschema.js`); the
firmware refuses the rest. All of these run in **foxlib** (CircuitPython);
**foxlib-c** on the ESP32s runs all of them since 0.1.24 (the `stealth`
rows from 0.1.23); none benched yet.

| feature | section | needs | ESP32 C6 / C5 / S3 | ESP32-C3 bare (BLE only) | nRF52840 |
|---|---|---|---|---|---|
| MAC and name rotation per wake | `stealth.rotate_mac`, `rotate_name` | the radio in use | yes | yes | yes (BLE static-random address) |
| random duty jitter, scheduled start (after N s, or at a clock time) | `stealth.duty_jitter_s`, `start` | — (`at` needs the clock set at deploy) | yes | yes | yes |
| decoy names | `stealth.decoys` | the radio in use | yes | yes | yes |
| channel per wake, from a list | `stealth` + `net.channels` | Wi-Fi (5 GHz channels on the C5) | yes | — | — |
| variable power per wake or slot | `stealth.variable_power` | the radio's power steps (the nRF has no 9 dBm step) | yes | yes | yes |
| mode rotation (Wi-Fi AP ↔ probe ↔ BLE, in order or at random) | `stealth.modes` | two or more of the kinds the board has | yes (all three) | — (one kind) | — |
| the shell game across a fleet | `stealth.shell_game` | the clock set, and mode rotation's radios | yes | — | — |
| BLE only (the Wi-Fi radio never enabled) | `stealth.ble_only` | BLE | yes | already | already |
| hunter-tag proximity (`HUNT-<team>` tags, a log) | `sense.tags` | BLE scan | yes | yes | yes |
| relay / chain (wait for another fox's SSID, then up / down / toggle) | `sense.relay` | Wi-Fi scan | yes | — | — |
| honeypot log (who joins the AP; who probes for our names) | `sense.honeypot` | Wi-Fi; probe logging also needs `wifi.Monitor` in the CircuitPython build (runbook Q1, open) | yes (joins; probes per build) | — | — |
| crowd control (go quiet when too many phones are near) | `sense.crowd` | BLE scan | yes | yes | yes |
| stop after a time (`checkpoint.stop_at`) | `checkpoint` | the clock set | yes | yes | yes |
| Net → FM handoff (one fox pointing at the next) | page-level (`fleet.points_to`, the event sheet) | nothing on the board | yes | yes | yes |

Caveats that the table cannot hold: the ESP32-C3's CircuitPython heap is
the tight one (runbook Q6: which of these it keeps with a phone connected
is still to measure); the ESP32's BLE can refuse to advertise after a scan
and foxlib retries once (Q14), so `sense` on an ESP32 may cost an adapter
reset per wake; a shell-game fox on battery alone forgets its seat on a
power cycle unless the clock survives (Q10).

## 5. The fox-bench C firmware on the ESP32s, in one place

What `firmware/foxlib-c/esp32/` runs at 0.1.18, per the README's targets
table and the 2026-12-22 sessions:

| | C3 | C6 | C5 | S3 |
|---|---|---|---|---|
| image | `foxbench-esp32c3.bin`, IDF 5.4.2 | `foxbench-esp32c6.bin`, IDF 5.4.2 | `foxbench-esp32c5.bin`, **IDF 5.5** (production silicon) | `foxbench-esp32s3.bin`, IDF 5.4.2 |
| `wifi-beacon` | **on the air** | **on the air** | **on the air** (IDF 5.5) | **on the air** |
| `ble-beacon` (0.1.21) | **on the air** | **on the air** | **on the air** | **on the air** |
| `wifi-probe` (0.1.19) | built | **on the air** (21 probes sniffed) | built | built |
| `puzzle-beacon`'s payload, the stealth features (0.1.23) | built, not yet run | built, not yet run | built, not yet run | built, not yet run |
| `checkpoint` portal + BLE service, `sense` (0.1.24) | built, not yet run (portal beside BLE: to measure) | built, not yet run | built, not yet run | built, not yet run |
| `payload`, `stealth` | built (0.1.23) | built | built | built |
| `checkpoint`, `sense` | built (0.1.24) | built | built | built |
| free heap, Wi-Fi AP up (0.1.18) | ~71 KB | ~175 KB | ~60 KB (before PSRAM) | ~133 KB (before PSRAM) |
| free heap, BLE beacon up (0.1.21/22) | ~36 KB | ~125 KB | ~8.4 MB (PSRAM on) | ~8.4 MB (PSRAM on) |
| console | USB-Serial-JTAG: `fox.json` over `put`, banner, `health`, `scan`, `key`, `reload`; deep sleep takes the console away (not offered yet) | same | same | same |

The order of what comes next is in `firmware/foxlib-c/README.md`:
`wifi-probe`, then BLE (NimBLE; the C5's RAM decides how much), then the
checkpoint portal.

## 6. Reading the table from the page

The Board tab's picker shows the same thing one target at a time: the
Behavior tab lists only the templates with defaults for the chosen target,
the Payload tab shows only the kinds the template reads and only the
network knobs the board's radios allow, and the banner after a deploy says
`cfg=ok` or `cfg=partial(section,…)` for anything the firmware on that
board accepted but will not run. Bench → **Run diagnostics** writes a report
that `tools/session_close.py` turns into the hardware-log row that moves a
cell here from *yes* to **yes**.
