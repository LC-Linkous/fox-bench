# foxlib-c — fox-bench's native firmware

The `foxlib-c` device family: fox-bench's own firmware in C for boards that do
not run CircuitPython. Same contract as the CircuitPython foxes — `fox.json`
over `defaults.json` (CONFIG.md), the same templates, the `FOX …` banner, bench
actions — on a board the page talks to through a USB drive and a serial console
(the PicoFox), or through the serial console alone (the ESP32 boards:
PROTOCOL.md, "Files over the console").

Licence: GPL-3.0-or-later (`firmware/LICENSE`), like foxlib. FatFs under
`third_party/fatfs` has its own permissive licence.

```
core/        portable, hardware-free: json, report, cfg (FM), netcfg (network), filexfer, morse, melody, schedule, synth, sstv
picofox/     the Pico SDK application for the AI6YM PicoFox hardware (RP2040 + Si5351)
esp32/       the ESP-IDF application for the XIAO ESP32 boards (network foxes, no drive)
third_party/ FatFs R0.16
tests/       host builds: parity with foxlib, the runner against the simulator's scenarios
VERSION      firmware version (the banner's foxlib=c-<version>)
```

## Targets

| target | hardware | status |
|---|---|---|
| `picofox-foxlibc` | AI6YM PicoFox rev 2/3 (`hardware/picofox.json`, `docs/picofox.md`) | stable: on the air on a rev 3 board since October 2026 (keying, 8 kHz FM, live reload, console bench, firmware swap both ways); attenuator dB/step not yet metered |
| `esp32c3-foxlibc` | Seeed XIAO ESP32-C3 (`hardware/seeed_xiao_esp32c3.json`) | experimental: `wifi-beacon` on the air 2026-12-22 (0.1.18, deployed from the page, SSID and the configured MAC seen); `ble-beacon` on the air 2026-12-22 (0.1.22, 36 KB free with the beacon up, seen on a phone); `wifi-probe` (0.1.19) built, first sniffer session pending; `puzzle-beacon` and the stealth features built in 0.1.23, the checkpoint portal / BLE service and `sense` in 0.1.24 (36 KB free with a plain beacon up: the portal beside BLE is the open question here) |
| `esp32c6-foxlibc`, `esp32s3-foxlibc` | Seeed XIAO ESP32C6 / S3 | experimental: the same source built per chip by CI (`idf.py set-target`); `wifi-beacon` (0.1.18) and `ble-beacon` (0.1.21, the S3 with its 8 MB PSRAM as heap) on the air 2026-12-22, and `wifi-probe` on the C6 (21 probe requests heard by the sniffer board); their user LED is driven |
| `esp32c5-foxlibc` | Seeed XIAO ESP32C5 | experimental: built on ESP-IDF 5.5 (the production v1.0 silicon; a 5.4 image loops at boot on it); `wifi-beacon` (0.1.18) and `ble-beacon` (0.1.21, 8 MB PSRAM as heap: 8.4 MB free) on the air 2026-12-22; 5 GHz heard in its scan |

One application, four images: `esp32/` is built once per chip by CI's
`esp32` matrix, and `BOARD_ID` in the banner is `<idf target>-foxlibc`.

## What the PicoFox firmware does

- **USB**: a mass-storage drive `FOXBENCH` (the 15 MB of flash above the 1 MB
  program image, FAT, created on first boot with `fox.json`, `defaults.json`
  and a README) and a serial console (115200, any rate). At every boot the
  firmware also keeps `board.json` current — `{"board", "uid", "foxlib"}` —
  so a host that only sees the drive still knows which fox it is (the page
  stamps deploy rows with that UID and the fleet audit keys on it).
- **Configuration**: `fox.json` validated over `defaults.json` exactly as
  foxlib does (`core/cfg.c` is tested against `foxlib/cfg.py` and
  `js/model/schema.js`). Compiled-in morse-songs defaults are the last resort.
  About 1.5 s after the host's last write to the drive the fox reloads.
  Fixed pools: a 24 KB file buffer, 4096 JSON values, 16 songs × 256 notes,
  16 frequencies, 4 ranges; past them the banner says
  `cfg=default(too_large)` (file or value count) or `partial(...)` (a list
  cut short), and the page's checks refuse to write such a file
  (`js/model/foxlibc-limits.js`, held equal to the headers by `tests/parity.py`).
- **Behaviour**: foxlib's cycle (`foxlib/cycle.py`) as a state machine:
  Morse ID, songs, QRSS message, fixed / popcorn / resurrection schedules
  (same seeded LCG), plan rotation with QSY announcements, keydown limit,
  dead-phase wakes, SSTV (Robot 36 grayscale, streamed from `images.bin`
  one image per cycle, the test card when there are none). Every template:
  morse-songs, morse-sstv, morse-qrss, popcorn, resurrection, freq-rotator,
  composite.
- **Radio**: core 1 owns the Si5351. The carrier is PLLA × (a + b/c) with
  MultiSynth0 an integer /6; FM is done by rewriting the PLLA fraction once
  per sample at `radio.sample_rate` (8000 default), deviation from
  `radio.id_deviation_hz` / `radio.audio_deviation_hz`, with pre-emphasis and
  the `bright` tone shape synthesised in integer math (`core/synth.c`, the
  same renderer as the page's WAV preview); SSTV segments are pure tones at
  flat deviation (`audio_deviation_hz`), played back to back with the ID on
  one carrier. Keying = CLK0 output enable +
  amplifier enable. Attenuation (rev 3) through the BVA1761 serial interface
  — the word is written on every config reload (rev 3), attenuation 0
  included. The board accepts the codes; the dB per step is not confirmed
  with a power meter, and the word format the firmware clocks out (8 bits,
  code<<1, `player.c atten_write`) is **unverified** against the datasheet's
  timing diagram — `docs/picofox.md` describes the interface it was
  written from. Until measured, treat the steps as nominal.
- **Staying off the air when it should**: the cycle's keydown budget is
  enforced by the player in samples *and* by core 0 on the wall clock
  (`keydown_guard`, 2 s grace; 10 min hard cap when the cfg has no limits);
  if core 1 ever stops answering, core 0 switches the amplifier off itself,
  reports `radio=core1_dead`, and the hardware watchdog (8 s) reboots the
  board — `si5351_init` disables the outputs before anything else, even
  when the chip does not answer its status read. `reboot`, `bootsel` and
  the 1200-baud touch unkey first. Before every flash write core 0 parks
  the FM loop between two samples so the lockout never lands inside an
  I²C transfer; a write that times out anyway is followed by a controller
  abort (or a 9-clock bus clear) and a full PLL-register rewrite, counted
  in `status` as `i2c_errors=`.
- **Drive writes by the operating system** (`.DS_Store`, `System Volume
  Information`, Spotlight) do not restart the cycle: after the host's writes
  settle the firmware compares a signature of `fox.json`, `defaults.json`
  and the image file's size with what it last loaded and reloads only when
  they differ. An ejected drive comes back when the cable is replugged
  (the eject belonged to the old USB session). `radio.correction_ppm` is
  applied to the reference before the carrier is computed (`status` shows
  `correction_ppm=`).
- **Console** (`picofox/console.c`): banner at boot, when a terminal opens and
  after every reload; the fox log (`cycle N @ f`, `morse: …`, `song: …`);
  commands `help status key <s> tone <hz> <s> id freq <mhz> atten <n> batt
  files put <name> <size> get <name> rm <name> reload stop uid version
  reboot bootsel`, each answered with `ok` or `err: …`. `bootsel` jumps to
  the UF2 bootloader (the RPI-RP2 drive appears) so the vendor firmware can
  go back without touching the button. From 0.1.12 the files travel over
  the console too (`put` / `get` / `rm`, PROTOCOL.md "Files over the
  console"): a script — `tools/hw_smoke.py --board picofox-foxlibc` — or a
  terminal can configure the fox without mounting its drive, and a put of
  `fox.json` or `defaults.json` reloads it like a drive write does. The
  body lands in the fox's own file buffer (the RP2040 has no room for a
  second), and a drive write that settles while a put is in flight waits.
- **No LED, no battery voltage** on this hardware: the log carries the status,
  `batt` reports only whether the charger is active.
- **`(player late on N samples)`** is printed when more than two of core 1's
  125 µs FM samples were late in one transmission. One or two per transmission
  is core 0's own console printing (a long `status` reply) and is not
  reported; more means a flash write landed mid-stream or something stalled,
  and is worth a look.

## What the ESP32 firmware does (`esp32/`)

- **Console only**: the USB-Serial-JTAG port the board is flashed through is
  the whole interface — no drive. `fox.json` and `defaults.json` live in a
  SPIFFS partition and travel as base64 over the console (`put <name>
  <size>` … `.`, `get <name>`, `rm <name>`; `core/filexfer.c`), verified by
  size and CRC-32; a put or rm of either config file reloads the fox about a
  second later, and the banner follows on the same console. Compiled-in
  `wifi-beacon` defaults are the last resort.
- **Configuration**: `core/netcfg.c` validates `fox.json` over
  `defaults.json` as foxlib's `netcfg.py` does (`tests/netcfg_parity.py`
  runs both over `firmware/sim/schema_corpus.json`): the board's radios
  (`wifi24`, `wifi5`, `ble`) decide which `net.kind` and channels are
  accepted; a feature section the firmware has not built yet is reported
  `not in this firmware` and the fox runs without it; deep sleep is refused
  when the checkpoint portal is on.
- **Behaviour**: the duty cycle (`schedule.wake_s` / `sleep_s`) with the
  radio up and down; `sleep: "deep"` deep-sleeps between wakes (the console
  goes away with it — the page's Listen only waits for it to come back).
- **Radios** (`esp32/main/netfox.c`): `wifi-ap` is a soft AP with the
  configured name, MAC, channel and power (AP+STA mode, so a `scan` works
  while the beacon is up); `wifi-probe` (0.1.19) is a station with the
  configured MAC that runs a directed active scan for the fox's own name
  every 2 s while awake — the driver sends the probe requests carrying that
  SSID on every channel, nothing is joined, and a sniffer sees name and MAC,
  as from `netradio.py`'s failing `connect()`. `ble` (0.1.21, `esp32/main/ble.c`
  on NimBLE) sends the same advertisement `BleBeacon` does — one
  manufacturer-data structure in the iBeacon layout (UUID, major, minor,
  signal power), the complete local name in the scan response,
  non-connectable, at the configured interval and power — from a static
  random address that is the configured MAC with its two top bits set; a
  BLE fox never starts the Wi-Fi driver, and its `scan` is a 3 s passive
  BLE scan (`-dBm name address`).
- **Payload and stealth** (0.1.23; `core/netpayload.c`, `core/netstealth.c`,
  `core/netfeat.c` for the sections' parsing, the glue in `netfox.c`): the
  `payload` section as `netpayload.py` — rotating names, the Morse of a
  word as the name, iBeacon major/minor as a code, Eddystone-URL and -TLM
  frames interleaved with the beacon's, a split clue on the other radio —
  and the `stealth` section with `netvary.py` and `netmodes.py` — MAC and
  name rotation, duty jitter, a silent start (after N s or at a clock
  time, remembered through a deep sleep), decoy SSIDs, BLE-only, variable
  power per wake or slot, a channel per wake, probe SSIDs per wake or
  inside it, mode rotation (AP / probe / BLE per wake) and the shell game.
  Every random draw seeds from the chip's MAC and the cycle exactly as the
  Python `Rng` does, so a C fox and a CircuitPython fox with the same
  config make the same choices (`tests/netfeat_test.c` holds the Python
  values). Each wake is planned first (kind, name, MAC, channel, power)
  and the radio comes up with the plan.
- **Checkpoint and sense** (0.1.24; `core/netserve.c` for the protocol
  pieces, `esp32/main/serve.c` and `sense.c` for the glue): the sign-in page
  on port 80 (`esp_http_server`, every path answered so a phone's
  captive-portal probe lands on it) with the callsign form, captive DNS on
  port 53, `finds.csv`, `stop_at` (the `done` state), and the BLE service
  (a connectable advertisement carrying the service UUID; the code to read,
  a callsign to write — beside a Wi-Fi fox it rides on a second BLE
  beacon); hunter tags and the crowd count from one BLE scan before each
  wake, the relay's Wi-Fi scan for the other fox (`up` / `down` / `toggle`),
  the honeypot's join log and — on every ESP32, the IDF has promiscuous
  mode — its probe-request listen on the wake's channel, into `near.csv`
  (no addresses written, as on CircuitPython). A wake the sense section
  vetoes is spent silent (`cycle N skipped: …`). Nothing is `partial` any
  more: `cfg=ok` means the whole contract. Per-target `sdkconfig.defaults.<chip>`:
  the C3's Wi-Fi buffers trimmed, the S3's and C5's PSRAM on as heap.
- **Console** (`esp32/main/console.c`): `help status key <s> scan health
  clock files put get rm reload stop uid version reboot`; `clock
  YYYY-MM-DDTHH:MM:SS` sets the board clock (the page's wall time, as the
  REPL foxes get it; `core/clock.c`), read back as `clock=` in the banner —
  `unset` after a power cycle, the time, or the time with `(rc)` when it
  came through a deep sleep on the RC oscillator (0.1–1 % drift,
  `docs/foxlib-c-esp32-plan.md` §4); `health` answers the
  JSON the Bench tab's health card and `hw_smoke` read; `scan` answers
  `-<dBm> ch<n> <name>` lines like the CircuitPython foxes' `rssi`.
- **LED**: `pins.led` when the hardware has one (the bare XIAO C3 has none).

## Build

```
export PICO_SDK_PATH=/path/to/pico-sdk          # 2.1.x with lib/tinyusb initialised
cmake -S firmware/foxlib-c/picofox -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build                              # -> build/foxbench-picofox.uf2
```

CI (`.github/workflows/ci.yml`, job `foxlib-c`) builds it on every push
with a pinned toolchain — xPack GNU Arm Embedded GCC 15.2.1-1.1, fetched by
sha256, and pico-sdk 2.1.1 by commit `bddd20f9` — so a given commit always
yields the same bytes. `tools/build_info.py` writes `foxbench-picofox.json`
beside the UF2 (`version`, `commit`, `pico_sdk`, `gcc`, `sha256`, `size`,
`text`, `bss`, `built`) and fails the job when static RAM (`bss`) exceeds
220 000 B of the RP2040's 264 KB. After every test job has passed, the
`deploy` job places both files at `firmware/foxlib-c/picofox/` on the site;
the Board tab shows the fingerprint and refuses a fetched image whose
sha256 or size differ from it. A UF2 built elsewhere (another GCC) is a
different binary: flash it for bench iterations, but the one to hand out
is the site's. To build the same bytes locally, use the same xPack release
and `PICO_SDK_PATH` at that commit.

For the ESP32 boards, with ESP-IDF 5.4.2 exported (5.5.1 for the C5: the
production v1.0 silicon on a shipping XIAO ESP32C5 is unknown to 5.4, whose
image boots only on the preview chips):

```
cd firmware/foxlib-c/esp32
idf.py set-target esp32c3 build            # also esp32c6, esp32s3, esp32c5
idf.py merge-bin -o foxbench-esp32c3.bin   # -> build/foxbench-esp32c3.bin (bootloader + partitions + app, for 0x0)
idf.py -p /dev/ttyACM0 flash               # or the Board tab, with the site's .bin at 0x0
```

CI's `esp32` job builds the same in the `espressif/idf` container of that version,
`tools/build_info_esp.py` writes `foxbench-esp32c3.json` beside the merged
image (`version`, `commit`, `idf`, `gcc`, `sha256`, `size`, `built`), and
the `deploy` job places both at `firmware/foxlib-c/esp32/` on the site.

## Tests (no hardware)

```
make -C firmware/foxlib-c/tests check
make -C firmware/foxlib-c/esp32/host_check check     # the ESP32 application against stand-in IDF headers: compiles
```

The host builds run under AddressSanitizer and UBSan (`SANITIZE=` to turn
them off); the runner's summary names why each skipped scenario could not
run on this board.

- `parity.py`: the C core against foxlib (Python) — identical Morse, song and
  SSTV event streams, identical schedule sequences, identical `cfg=` status lines
  for every template default and a set of bad `fox.json` files; and against
  the page's validator for the pinless family; synth sanity.
- `sim.py`: `picofox/fox.c` built for the host against stubbed hardware
  (`tests/host_sim/`), run through the Python simulator's own scenarios
  (`firmware/sim/scenarios.json`) and judged by its decoder — the banner,
  the decoded ID, kinds of audio, waits, keydown cuts, retunes, dead wakes.
- `netcfg_parity.py`: `core/netcfg.c` against `foxlib/netcfg.py` over the
  schema corpus — the same status word, items and effective configuration
  for every case without a feature section (those are not in C yet).
- `console_test.py`: the real `picofox/console.c` (command parser, reply
  text, the `bootsel` path) built for the host over a stub TinyUSB CDC
  (`build/console_sim`), fed every command in `console_corpus.json` — and the
  page's `FakeConsoleLink` fed the same, so the fake the demo and the page's
  unit tests run against cannot drift from the firmware's replies.
- `si5351_ref.py`: the real `picofox/si5351.c` over a fake I²C controller
  holding a register image (`build/si5351_sim`), swept across the 2 m band
  and compared with the datasheet's formulas (AN619): divider choice and VCO
  range, PLLA register encoding, carrier error < 2 Hz, deviation counts, the
  6-byte FM offset write and its no-op on an unchanged value, the recovery
  path after a timed-out write (controller abort; bus clear + re-init when
  the abort sticks), `correction_ppm`.
- `player_test.py`: the real `picofox/player.c` and `si5351.c` on the host
  (`build/player_sim`): core 1 is a thread on the virtual clock and the only
  thing that advances it, so what the fake bus records is core 1's timing
  alone. The fake decodes every Si5351 offset write back to deviation counts
  and logs the AMP_EN, SCL/SDA and ATTN_LE edges, so the keyer, the synth
  and the sample pump are checked as one chain: the Morse events for
  `PARIS` at 20 wpm from `core_dump morse` come back off the bus edge for
  edge (each tone starts within one 5 ms ramp of its event edge, lasts the
  event's length, every write lands on a 125 µs sample boundary, no sample
  late); two plays under one key; STOP mid-stream (`cut`, offset returned
  to 0, `cur` cleared in µs); `max_samples`; an empty event list (done at
  once, nothing on the bus); the flash-write bus hold (no write during the
  hold, exactly one resync); the attenuator word (`code<<1`, MSB first, one
  LE pulse, refused mid-stream and on a rev 2 board, the Si5351 fine after
  the pins are handed back); and a hung core 1 (core 0 gives up after
  `CALL_TIMEOUT_US`, unkeys the amplifier itself, fails later calls fast).
- The page smoke test boots a deploy set exported for this target in the
  same host simulation.

- `json_fuzz.c` (`make fuzz`, also part of `check`): deterministic mutations
  of every template's defaults through the parser and the validator under
  ASan/UBSan — 20 000 per CI run; `FUZZ_ITERS=200000 make fuzz` for a longer
  session, and the seed in the Makefile reproduces any report.

Not on the host: `flash_disk.c` / `msc_disk.c` / `fs.c` (the USB drive) —
those run only on a board. `player.c`'s host run is a model of time (the fake
I²C write takes no time; the real one takes ~100 µs of the 125 µs period), so
`i2c_write_us` and bus contention are still bench measurements.

## Switching between the two firmwares

Both live in the first 1 MB of flash and share the FAT volume above it, so
a swap keeps the files. Board tab, firmware card, either direction:

1. select the target you want to end up on — "(fox-bench firmware)" or
   "(vendor firmware)" — and fetch its image (`Get fox-bench firmware`, or
   `Get pfoxr3v1.uf2`, which comes from the vendor's GitHub into the browser);
2. **Reboot into bootloader** (the 1200-baud touch on the serial port; both
   firmwares answer it — BOOTSEL is inside the case);
3. **2. Copy** (the card's button). The page verifies the bootloader drive disappears.

The loaded image belongs to the target it was loaded for; switching targets
forgets it. The drive keeps the name it was formatted with (`PicoFox` on a
unit the vendor firmware formatted), and each firmware ignores the other's
files: `fox.json`/`defaults.json` for ours, `settings.txt` and the WAVs for
theirs. Opening a drive whose files belong to the other firmware says so.

## First hardware session

`docs/bench-runbook.md` has the general checklist. For this target:
Board tab → "Get fox-bench firmware" → "Reboot into bootloader" (the
1200-baud touch; BOOTSEL is inside the case) → copy to RPI-RP2. A
`FOXBENCH` drive and a serial port appear. Listen only shows the banner;
`status` shows the measured I²C write time (must be well under 125 µs at
8 kHz) and the detected revision; `key 2` with a power meter checks the
amplifier-enable polarity; `atten 40` then `key 2` checks the attenuator
(rev 3). Then Deploy with your callsign and listen on a receiver.
