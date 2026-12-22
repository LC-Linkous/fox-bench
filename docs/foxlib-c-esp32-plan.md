# foxlib-c on the ESP32s — build plan for the network foxes in C

Status: drafted 2026-12-22 against foxlib-c 0.1.18 / page 0.18.41. Decided
with the first full pass of the C firmware behind us: `wifi-beacon` on the
air from the XIAO ESP32-C3, C6 and S3, deployed from the page, diagnostics
8/8 (`docs/hardware-log.md`); the C5 image on ESP-IDF 5.5, waiting for its
first row. Everything else the page offers for a console-configured fox is
accepted by the firmware and reported `not in this firmware` /
`cfg=partial(...)`. This is the plan to close that gap. The contract it
implements is the one the CircuitPython foxes already run
(`CONFIG.md`, `docs/network-fox-payloads-plan.md`); nothing new is added to
`fox.json` here except a clock.

## 0. Design rule

**Build everything for the C6, S3 and C5 without compromise; the C3 runs a
subset.** The C6 has the RAM, the S3 and C5 have 8 MB of PSRAM that one
`sdkconfig` line turns into heap. The C3 has 400 KB of SRAM and ~71 KB of
it free with a Wi-Fi AP up; it will take any two of {Wi-Fi, BLE, portal}
and all three only if the IDF's Wi-Fi buffers are trimmed. The firmware
never guesses: what a board cannot run, its banner says (`cfg=partial`,
`not in this firmware`), and the page's picker and catalog say the same
through `boards_tested` and status. Flash is not a constraint on any of the
four (app partition 1.66 MB, ~0.85 MB used; the chips have 4 MB).

A second rule, from the same evening: **each step is one firmware bump, one
hardware-log row, one `boards_tested` entry** — benchable on its own, by
the page's Run diagnostics or `tools/hw_smoke.py`, before the next starts.

## 1. What is listed and not implemented (0.1.18)

| offered by the page | state in the C firmware | where it is said |
|---|---|---|
| `wifi-probe`, `ble-beacon`, `puzzle-beacon`, `checkpoint` | `wifi-probe` built in 0.1.19, `ble-beacon` in 0.1.21 (a `puzzle-beacon` boots as a plain beacon until step 4); the `checkpoint` AP comes up without its portal | `esp32/main/netfox.c`, `ble.c` |
| `payload`, `stealth` sections | built in 0.1.23 (`core/netfeat.c`, `netpayload.c`, `netstealth.c`; the glue in `netfox.c`) | — |
| `checkpoint`, `sense` sections | built in 0.1.24 (`core/netserve.c`, `esp32/main/serve.c`, `sense.c`) | — |
| deep sleep (`schedule.sleep: "deep"`) | implemented (`esp_deep_sleep`), never run on a bench — the console vanishes while asleep | `netfox.c` |
| a clock | built in 0.1.20: console `clock`, set by the page and `hw_smoke.py` at deploy, `clock=` in the banner (`(rc)` after a deep sleep) | `netfox.c`, `core/clock.c` |

For reference, the holes on the CircuitPython side that the C port can
close rather than copy: honeypot probe logging needs `wifi.Monitor` there
(runbook Q1, open per chip) — every ESP32 has promiscuous mode in the IDF;
the C5's 5 GHz AP waits on CircuitPython — the IDF has it; a hidden SSID is
impossible there — `ssid_hidden` is a flag here (already set in
`netfox.c`).

## 2. The port, item by item

The Python side is ~2,000 lines across `netradio.py`, `netpayload.py`,
`netstealth.py` (+ `netvary.py`, `netmodes.py`), `netsense.py`,
`netcheckpoint.py`. The rule for where C goes: anything that is logic over
data (frames, choosers, schedules, the find log) goes in `core/` and gets a
host test against the Python module's own test vectors; only the radio
calls live in `esp32/main/`.

| item | the C port | size | depends on |
|---|---|---|---|
| **`wifi-probe`** | STA mode, `esp_wifi_set_mac(WIFI_IF_STA)`, one directed `esp_wifi_scan_start` per SSID in `net.ssids` each wake — the IDF sends the probe requests; the sniffer board counts them | ~100 lines in `netfox.c`, no new component | nothing; `tools/sniffer` + `hw_smoke.py --sniffer` already exist |
| **clock** | console `clock <epoch> [tz]` → `settimeofday`; the page and `hw_smoke.py` send it with every deploy (as the REPL path does); banner `clock=set` / `clock=unset` and, after a deep sleep, `clock=set(rc)` — the time source is stated, not hidden | ~40 lines + page glue | nothing |
| **`ble-beacon`** | NimBLE on (`CONFIG_BT_ENABLED`, `CONFIG_BT_NIMBLE_ENABLED`, per-target `sdkconfig`); non-connectable advertising with the device name; static-random address from `net.mac`; `key` and `scan` learn the BLE kind | ~200 lines + config; +250 KB flash, +40–80 KB RAM | nothing |
| **`payload`** → `puzzle-beacon` | `core/netpayload.c`: iBeacon major/minor, Eddystone-URL (the URL encoder) and -TLM frames, the Morse of a word as a name, rotation and interleave; the ESP32 side feeds the frames to NimBLE (and the name to the AP for Wi-Fi kinds) | ~250 core + 50 glue | `ble-beacon` |
| **`stealth`** | `core/netstealth.c`: the per-wake chooser (MAC, name, decoys, channel from `net.channels`, power, duty jitter), `start` (after N s / at a time), mode rotation, the shell-game seat, `ble_only`; one seeded RNG shared with the Python one so the sheet's prediction holds | ~350 core + 80 glue | `ble-beacon` for mode rotation; the **clock** for `start.at` and the shell game |
| **`sense`** | `relay`: a Wi-Fi scan for the other fox's name (the `scan` command's code); `honeypot` joins: `WIFI_EVENT_AP_STACONNECTED`; honeypot probes: `esp_wifi_set_promiscuous` with a management-frame filter; `tags` and `crowd`: a NimBLE scan; `NearLog` in `core/` | ~350 lines | `ble-beacon` for tags/crowd |
| **`checkpoint`** | the portal: softAP + the IDF's DHCP server, captive DNS (one UDP socket answering everything with the fox's address), `esp_http_server` for the page (GET), the form (POST, `Content-Length`), `finds.csv` on SPIFFS, `stop_at`; `checkpoint.ble`: a NimBLE GATT service with the code characteristic | ~450 lines; the largest | `ble-beacon` for the service; the **clock** for `stop_at` |
| **deep sleep** | nothing to write; a bench session: RTC-timer wake, USB re-enumeration, state back from RTC memory / `fox.json` | 0 | — |

### Memory on the C3, specifically

What is spent today with the AP up: the IDF's Wi-Fi driver buffers and
lwIP pools, FreeRTOS task stacks, and ours — a 24 KB console RX ring, a
24 KB file buffer, one JSON document. What the IDF will give back without
a visible effect on a one-client AP: fewer static RX buffers, AMPDU off,
smaller lwIP pools — 20–40 KB in the usual case. Ours: the ring and the
file buffer never need to exist at the same time (a `put` is the only
thing that fills the file buffer, and it comes through the ring), so one
24 KB region serves both. The order of the plan puts the BLE stack on the
C3 early (step 3) so the first real heap number decides the rest, instead
of a guess.

## 3. Boards: what each will take

| | C3 | C6 | C5 | S3 |
|---|---|---|---|---|
| RAM free, Wi-Fi AP up, 0.1.18 | **71 KB** | 175 KB | 60 KB (PSRAM off) | 133 KB |
| RAM free, BLE beacon up, 0.1.21/22 | **36 KB** (P1: fits) | 125 KB | **8.37 MB** (PSRAM on) | **8.40 MB** (PSRAM on) |
| unused headroom | the trims above | — | 8 MB PSRAM on as heap since 0.1.21 | 8 MB PSRAM on as heap since 0.1.21 |
| `wifi-beacon` | on the air | on the air | on the air (IDF 5.5 image, 2026-12-22) | on the air |
| `wifi-probe` | yes | **on the air** (sniffed) | yes | yes |
| BLE (NimBLE) | **BLE-only fits: 36 KB free on the air (2026-12-22)**; Wi-Fi + BLE at once (mode rotation, split clue) is still the measurement | yes (BLE 5.3), on the air | yes, on the air | yes, on the air |
| honeypot probe logging | yes (promiscuous mode) | yes | yes | yes |
| portal | fits as one hunter at a time (`max_clients: 1`); portal + BLE service: decided by step 3's number | yes | yes | yes |
| 5 GHz AP | — | — | **yes** (the IDF has it; CircuitPython does not yet) | — |
| the whole kit at once | no — a subset by design | yes | yes | yes, with PSRAM on |

The C3's subset, as planned: `wifi-beacon`, `wifi-probe`, `ble-beacon`,
`puzzle-beacon`, `stealth` (mode rotation to be measured), `sense`; the
portal if the number allows. Its catalog entry and `boards_tested` will say
exactly that, and the banner says it per fox.

## 4. Time, drift and sleep — what the docs must say

Two clocks, and the firmware says which one it is on.

- **Awake, and in the "off" mode** (CPU up, radio down between wakes —
  what every fox ran on 2026-12-22): time runs off the 40 MHz crystal,
  ±10–20 ppm, **one to two seconds a day**. Duty cycles are timed to the
  millisecond. Every absolute-time feature (`stealth.start.at`,
  `checkpoint.stop_at`, the shell-game seat) is good for a hunt day on
  this clock, once it has been set.
- **Deep sleep**: the crystal is off and the RTC domain runs on the chip's
  internal RC oscillator (~136–150 kHz). Raw it is ±5 % and
  temperature-dependent; the IDF calibrates it against the crystal at each
  boot, which brings it to **roughly 0.1–1 % in practice — 15 s to 2 min
  over a four-hour hunt**, worse cold than on the bench. None of the XIAO
  ESP32s carries a 32.768 kHz watch crystal, so there is no accurate-RTC
  option to switch on. (The XIAO nRF52840 has one, ±20 ppm through sleep;
  the PicoFox's RP2040 keeps its RTC off the 12 MHz crystal because it is
  never put dormant.)
- **Decided**: since foxes are reset and redeployed between hunts, being a
  minute or two off is acceptable for every design **except the shell
  game**, whose foxes must agree on the wake. **A shell-game fox cannot use
  deep sleep**; it stays quiet but awake ("off" mode) between wakes, which
  is the same silence on the air at ~15–25 mA instead of ~50–100 µA. The
  page refuses `stealth.shell_game` + `schedule.sleep: "deep"` the way it
  already refuses the portal + deep sleep; the firmware reports it as
  `partial` if a hand-written `fox.json` tries.
- **The clock does not survive a power cycle** on any of these boards (nor
  on CircuitPython). It survives deep sleep on the RC drift above. A fox
  switched off in the field is back to `clock=unset` and runs its relative
  schedule only; the banner says so. The cures are a GPS module (a
  different fox) or not switching it off.
- **Waking is reliable**: RTC timer, a GPIO (the XIAO's boot button is on
  an RTC pin on all four, so "press to wake" is possible), the LP core on
  the C6/C5. Wake is a reset — RAM cleared, bootloader again, up in
  ~150–300 ms, AP on the air ~0.5 s later (PHY calibration comes from
  NVS; the `failed to load RF calibration data` line is only the first boot
  after a full erase). State that must outlive a sleep (cycle count,
  seat, the clock) lives in RTC slow memory (8 KB C3/S3, 16 KB C6) or NVS.
- **What deep sleep costs and buys on a XIAO**: the chip sleeps at
  single-digit µA, the board's regulator and USB bridge put it at
  ~40–100 µA; "off" mode is ~15–25 mA — two days on a 1000 mAh cell. Deep
  sleep is for the fox left out for a week, and it takes the USB console
  away for every sleep (the port re-enumerates on wake, ~1 s on Linux;
  the page's Listen reconnects, Deploy has to catch an awake window).

These paragraphs are in `docs/bench-runbook.md` ("Time on the boards"),
`CONFIG.md` (`schedule.sleep`, the shell game) and the Payload tab's
deep-sleep info line since step 2 (page 0.18.43).

## 5. Order and size

Each step: a `firmware/foxlib-c/VERSION` bump, the host tests, a CI build
for all four, a row from the page's Run diagnostics or `hw_smoke.py`,
`session_close.py --apply`, and the template's `boards_tested`.

| step | what | bench evidence | size |
|---|---|---|---|
| **1** | `wifi-probe` on the four — *built, 0.1.19; on the air on the C6 2026-12-22, 21 probes heard by the sniffer* | `hw_smoke.py --sniffer` counts probe requests from the fox's MAC (runbook §3, the sniffer) on the C6; diagnostics on the others | S (one patch) |
| **2** | the clock: console command, deploy sends it, banner states the source; page refuses shell game + deep sleep; drift text in the docs — *built, 0.1.20 / page 0.18.43* | banner `clock=<time>` after a page deploy and after `hw_smoke.py`; `clock=<time>(rc)` after a deep-sleep wake | S |
| **3** | NimBLE `ble-beacon` — on the C6 first, then the same release on the C3 to read its heap; `scan` learns BLE; PSRAM on for the S3 and C5 while the `sdkconfig`s are open — *built, 0.1.21; `ble-beacon` on the air on all four 2026-12-22, PSRAM confirmed on the S3 and C5* | a phone sees the name; `key` with the BLE MAC; the C3's `mem=` with Wi-Fi off and with the AP up | M |
| **4** | `payload` in `core/` → `puzzle-beacon`; host test against `netpayload.py`'s frames — *built, 0.1.23* | a phone's beacon scanner shows the iBeacon / Eddystone frames; name rotation in the banner | M |
| **5** | `stealth` in `core/` (chooser, start, modes, shell game, `ble_only`) with netvary and netmodes; host test against the Python draws — *built, 0.1.23* | the sheet's per-wake plan matches the banner's `wifi-ap up: <name> (<mac>) ch<n>` lines over five wakes; the shell game across two boards | M–L |
| **6** | `sense` (relay, honeypot joins + probes, tags, crowd); `NearLog` in `core/` — *built, 0.1.24* | relay: two boards, one waits for the other; honeypot: the laptop joins and probes, `near.csv` read back; tags: a phone advertising `HUNT-…` | M |
| **7** | `checkpoint`: portal + DNS + `finds.csv` + `stop_at`; then the BLE service — *built, 0.1.24* | `hw_smoke.py --checkpoint` (the host joins the AP, GET, POST, the `finds.csv` row — runbook step 26a); step 25 for the service | L |
| **8** | deep sleep session; the C3's final subset written into its catalog entry | timer wake, USB back, state back; the C3 row says what it runs | S (no code expected) |

Rough totals: ~1,900 lines of C, of which ~1,000 in `core/` with host
tests; six firmware releases; one row per board per step where the board
takes the feature.

## 6. Experimental → stable

The catalog's rule is a hardware-log row per target; the three `-foxlibc`
targets with rows qualify today. Decided reading: stable means the family
works, not one template — so the four `-foxlibc` targets flip together
**after step 4** (all five templates run on the C6/S3/C5, the four the C3
takes on the C3), with `boards_tested` carrying the per-template truth and
the C3's entry naming its subset. Until then the picker keeps them behind
the checkbox with the "Console-configured fox" header, and `bench_queue.py`
lists them as experimental with their rows.

## 7. Open questions (to answer on the bench, not in advance)

| | question | decided by |
|---|---|---|
| P1 | The C3's free heap with NimBLE up: BLE-only — **36 KB (2026-12-22)**; AP + BLE still open | step 5 (mode rotation) |
| P2 | Does the IDF's directed scan send one probe per SSID per channel, or burst? — **answered 2026-12-22**: 21 probes with the name in 30 s (8 rounds) on a sniffer hopping 1/6/11, i.e. the SSID goes out on every channel each round, 2–3 land on the sniffer's | — |
| P3 | RC drift on a real deep-sleep cycle, bench vs cold | step 8: a fox put to sleep for an hour with the clock set, banner on wake against the laptop |
| P4 | 5 GHz AP on the C5: which channels the IDF allows as AP under the board's country setting (receive is confirmed: ch153 heard on 2026-12-22) | a `wifi-beacon` deploy with `net.channel: 36` |
| P5 | Whether the portal's `esp_http_server` fits beside NimBLE on the C3 | step 7 on the C3 |
| P6 | Promiscuous-mode probe logging while the AP is up: any effect on the AP's own clients | step 6 |
