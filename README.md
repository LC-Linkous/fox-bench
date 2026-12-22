# fox-bench

*fox-bench is in daily use on the bench and mostly stable. The parts that are not are marked **experimental** — in the page (a target behind a checkbox), in the catalog (`status`), and in this README — and a target becomes stable only once a hardware-log row backs it.*

**fox-bench** is a browser workbench for small, portable fox transmitters: configure a fox, write its firmware and settings over USB, hear and see what it will transmit before it goes on the air, test it on the bench, and keep a log of the fleet. Chrome or Edge; nothing to install.

It began with amateur-radio FM foxes and grew to Wi-Fi and Bluetooth ones:

- **FM foxes** (2 m / 70 cm, Morse, songs, SSTV, QRSS…): a CircuitPython board with a NiceRF SA868 module running our firmware, and the AI6YM PicoFox — with its vendor firmware, or with fox-bench's own C firmware.
- **Network foxes** (a Wi-Fi access point, a Wi-Fi probing station, a BLE beacon, a captive sign-in page with a find log): bare ESP32 and nRF52840 boards running CircuitPython, and — experimental — the XIAO ESP32s running fox-bench's C firmware with no CircuitPython under it.

**Use it:** https://lc-linkous.github.io/fox-bench/ — *Try without hardware* runs the whole page against a simulated board.

## Where it stands (v0.18)

- **FM foxes.** All seven FM templates have been deployed from the page to a XIAO ESP32-C3 + SA868 and run on 2 m and 70 cm (`tools/hw_smoke.py`; `docs/hardware-log.md`). CircuitPython itself can be flashed onto a bare board from the Board tab, one at a time or as a batch.
- **Network foxes on CircuitPython.** The same firmware runs a Wi-Fi access point, a Wi-Fi probing station or a BLE beacon on a duty cycle — the callsign or a chosen name as the SSID / device name, a chosen MAC — on bare boards listed by chip: ESP32-C3, -C6, -C5, -S3, nRF52840 (the XIAO C3 / C6 / C5 / S3 and nRF52840, the Waveshare ESP32-S3-Nano, the Arduino Nano 33 BLE). Every chip target has a hardware-log row; the S3-Nano and Nano 33 BLE variants have not been on the bench.
- **Contest features** on the network foxes, configured per fox on the Payload tab: what the fox says (rotating names, codes, Eddystone frames, split clues), what it serves (a captive sign-in page with a code and a find log, a BLE service), what it listens for (hunter tags, another fox, a crowd, who joins or probes), and how hard it is to find (MAC and name rotation, channel and power per wake, mode rotation, a shell game across the fleet, scheduled start and stop) — plus an event sheet of what every fox shows on the air and a handoff from one fox to the next (`docs/network-fox-payloads-plan.md`). The five network templates (three beacons, `puzzle-beacon`, `checkpoint`) have run on the XIAO S3, C6 and C5, found by a phone and by the laptop, the sign-in page and find log read back; the XIAO C3 runs the two BLE ones (its CircuitPython core cannot hold a Wi-Fi fox: `boards/esp32c3.json` says why); the nRF52840 runs the two BLE ones.
- **The PicoFox, two ways.** With its **vendor firmware** the page writes its settings, renders its audio and Morse-ID files, and draws the cycle that firmware runs (`docs/picofox.md`). With **fox-bench's own firmware** (`firmware/foxlib-c/`, GPL-3.0-or-later) it takes `fox.json` and every template the CircuitPython foxes have, SSTV included, FM at 8 kHz with pre-emphasis, a banner and bench commands over its serial console, and — from 0.1.12 — its files over that console too, so a script can configure it without mounting the drive. Flashed from the Board tab as a UF2 and swapped with the vendor's from the same card; on the air on a rev 3 board since October 2026.
- **The C firmware on the ESP32s** (*experimental*). The same `foxlib-c` core, built per chip by CI for the XIAO ESP32-C3, C6, C5 and S3, as **console-configured foxes**: no drive, `fox.json` over the serial console, flashed from the Board tab at `0x0`. `wifi-beacon` and `ble-beacon` are on the air on all four (deployed from the page; the SSIDs seen by the laptop, the beacons by a phone; the C5 on an ESP-IDF 5.5 image, its production silicon being unknown to 5.4; the S3's and C5's 8 MB PSRAM is heap); `wifi-probe`, the BLE templates and the checkpoint portal are accepted but not built yet (the banner says `not in this firmware`).
- **Bench and fleet.** The Bench tab's **Run diagnostics** runs the standard checks on whatever is connected and writes a report in the bench script's shape, so a tester's file closes a session like a bench run's. The Fleet tab keeps the log.
- **CI.** Every push runs the firmware simulator (`firmware/sim/`), the REPL and console protocols against fake boards and the page itself in headless Chromium (`tests/`), a lint of every descriptor (`tools/check_catalog.py`), the C firmware's host tests, and builds the PicoFox UF2 and the four ESP32 images; the site deploys from `main` only after the page, simulator and PicoFox jobs pass, carrying what that run built (`.github/workflows/ci.yml`). See `tests/README.md`; releases are tags (`CONTRIBUTING.md`, `CHANGELOG.md`).

## Families and boards

Three **families** — what the fox's program is and how it reaches the board:

| family | the fox's program | what the page writes | boards |
|---|---|---|---|
| `foxlib` | CircuitPython: `firmware/foxlib/` + a template's `code.py`, as source or precompiled `.mpy` | `code.py`, `fox.json`, `defaults.json`, `foxlib/`, `safemode.py` over the REPL | an ESP32 or nRF52840 running CircuitPython — bare, for the network foxes; with an SA868/SA818 module, for FM |
| `foxlib-c` | C: `firmware/foxlib-c/`, built by CI to a UF2 (PicoFox) or a `.bin` (ESP32) | PicoFox: the UF2 onto the BOOTSEL drive, `fox.json` + `defaults.json` onto the `FOXBENCH` drive or over its console. ESP32: the `.bin` flashed at `0x0`, the two files over the serial console (no drive) | the AI6YM PicoFox (RP2040 + SI5351, 2 m FM); the XIAO ESP32-C3, C6, C5 and S3 as network foxes (experimental) |
| `drive` | the vendor's own firmware, not ours | `settings.txt`, the audio and Morse-ID `.wav` files, onto its drive | the AI6YM PicoFox with its vendor firmware |

What has been on a bench (`docs/hardware-log.md` has the rows; `python3 tools/bench_queue.py` derives the *tested* column from them and says what the next session has to show):

| board | target(s) | radios | tested | what was shown |
|---|---|---|---|---|
| Seeed XIAO ESP32-C3 + SA868 | `seeed_xiao_esp32c3` (stable) | FM via the module | 2026-10 | all seven FM templates on the air, 2 m and 70 cm; last row on foxlib 1.2.0 — re-run due |
| AI6YM PicoFox rev 3 | `picofox-vendor`, `picofox-foxlibc` (stable) | 2 m FM | 2026-10 | vendor firmware driven from the page; fox-bench firmware on the air (Morse + songs, Morse + SSTV); last row on foxlib-c 0.1.10 — re-run due |
| Seeed XIAO ESP32S3 (Sense) | `esp32s3` (stable) | Wi-Fi, BLE | 2026-11 | all five network templates; a phone and the laptop found them; the captive sign-in page and its find log read back |
| Seeed XIAO ESP32-C3 (bare) | `esp32c3` (stable, BLE only) | BLE (the chip's Wi-Fi is not offered) | 2026-11 | boots a network fox from `.mpy` with ~36 KB free, then the CircuitPython core hard-faults while the Wi-Fi AP runs; the BLE beacon and puzzle beacon hold their wakes with 27–31 KB free |
| Seeed XIAO ESP32C6 | `esp32c6` (stable) | Wi-Fi, BLE | 2026-11 | all five network templates from `.mpy`, 114–156 KB free after init; found by the laptop, the sign-in page and find log read back |
| Seeed XIAO ESP32C5 | `esp32c5` (stable) | Wi-Fi 2.4/5, BLE | 2026-11 | all five network templates from `.mpy`, 8.2 MB free (PSRAM); found by the laptop, the sign-in page and find log read back; 5 GHz receive seen, a channel-36 AP waits for a CircuitPython newer than 10.3.2 |
| Seeed XIAO nRF52840 / Sense | `nrf52840` (stable) | BLE | 2026-11 | `ble-beacon` and `puzzle-beacon` from `.mpy`, 73 KB free; CircuitPython as a `.uf2` on the XIAO-SENSE drive; the one-way nRF watchdog noted in the runbook |
| Seeed XIAO ESP32-C3 / C6 / C5 / S3 (bare, C firmware) | `esp32c3-foxlibc`, `esp32c6-foxlibc`, `esp32c5-foxlibc`, `esp32s3-foxlibc` (experimental) | Wi-Fi (2.4; 5 GHz on the C5), BLE | 2026-12 | `wifi-beacon` (0.1.18) and `ble-beacon` (0.1.21) deployed from the page and on the air on all four (page diagnostics 8/8, rows 2026-12-22; the C5 on its IDF 5.5 image; 36 KB free on the C3 with the beacon up, 8.4 MB on the S3 and C5); `wifi-probe` built, not yet sniffed; the puzzle payload and the portal report `partial` |
| Waveshare ESP32-S3-Nano | `esp32s3` | Wi-Fi, BLE | — | described from the Arduino Nano ESP32 build; nothing run |
| Arduino Nano 33 BLE | `nrf52840` | BLE | — | described; CircuitPython needs `bossac`; nothing run |

`docs/boards-and-templates.md` turns this into the full matrix: every template, payload and contest feature against every board. A target is **stable** when a hardware-log row backs it and **experimental** until then; the page hides experimental targets behind a checkbox. A row that is older than the firmware the catalog ships is a re-run the queue asks for, not a verification.

## What is where

| | |
|---|---|
| `DESIGN.md` | architecture: descriptors, templates, foxlib, tabs |
| `CONFIG.md` | the `fox.json` contract, validated by the page and the firmware |
| `PROTOCOL.md` | the raw-REPL exchange byte by byte, and the console protocol (commands, files over the console) |
| `index.html`, `css/`, `js/` | the page (no build step, ES modules) |
| `hardware/`, `boards/`, `modules/`, `bands.json` | descriptors: physical designs, targets (hardware + firmware + family), radio modules, band plans |
| `firmware/foxlib/` | the CircuitPython firmware library |
| `firmware/foxlib-c/` | the C firmware: a portable core, the PicoFox application (Pico SDK) and the ESP32 application (ESP-IDF), with host tests |
| `firmware/templates/<id>/` | one `code.py`, manifest and per-board defaults per fox behaviour |
| `firmware/sim/` | simulator: mocked hardware, virtual clock, scenarios, Python/JS parity |
| `firmware/sim/pty_board.py` | the simulated board on a pseudo-terminal (REPL, or a foxlib-c console with `--console`), for testing serial tools without hardware |
| `tests/` | page smoke test (Playwright) and protocol tests against fake boards |
| `tools/hw_smoke.py` | bench script: every template on a real board — REPL boards and foxlib-c consoles — banner + bench + memory, JSON report, optional recording |
| `tools/replay_check.py` | replays a `hw_smoke.py --record` file into the pty board and checks it (`docs/bench-runbook.md`) |
| `tools/session_close.py` | after a bench run or a page diagnostics report: the hardware-log row and the `boards_tested` additions |
| `tools/bench_queue.py` | what the next bench sessions have to show, derived from the catalog and `docs/hardware-log.md`; `--check` runs in CI |
| `tools/sniffer/` | CircuitPython for a second board: prints every Wi-Fi probe request it hears as line-JSON, so `hw_smoke.py --sniffer` can verify the wifi-probe fox over the air |
| `tools/batch_flash.py`, `tools/check_fleet.py` | headless CircuitPython batch flasher and the fleet-CSV check, same rules as the Fleet tab |
| `tools/check_catalog.py`, `tools/check_docs.py`, `tools/check_ci.py` | the lints CI runs: descriptors and version bumps, paths named in the docs, the workflow file |
| `flasher/` | CircuitPython / ESP32 flashing component (esptool-js bundled; Apache-2.0, licensed separately) |
| `docs/boards-and-templates.md` | what runs where: the boards, each template, payload and contest feature against each board, and what the C firmware runs on the ESP32s |
| `docs/build-and-flash.md` | the pipeline in diagrams: the three families, how a template becomes files on a board, which foxlib files go, source vs `.mpy`, what CI builds on every push and what is pinned where |
| `docs/validating-a-fox.md` | the tester's page: firmware on, deploy, Run diagnostics, the sniffer for `wifi-probe`, the row — Linux and Windows commands, what each step prints |
| `docs/bench-runbook.md` | the one page for the bench: the queue as commands, what each should print, the network-fox tick-list, a new board's first session, how recordings and diagnostics reports become rows and CI tests |
| `docs/picofox.md` | the PicoFox: its hardware from the schematic (what foxlib-c is written against) and what its vendor firmware reads and does |
| `docs/network-fox-payloads-plan.md` | plan for contest payloads on the network foxes: puzzles, checkpoint portal, sensing, stealth |
| `docs/foxlib-c-esp32-plan.md` | plan for the rest of the network foxes in C on the ESP32s: the port step by step, which board takes what, time and sleep, when the targets go stable |

## Running locally

```
python -m http.server 8000
```

then open http://localhost:8000/ — module scripts don't load from `file://`.

Tests: the full local sequence is in `tests/README.md` (catalog and docs lint, the two simulators, the C firmware's host tests, the page's unit and smoke suites); CI runs the same.

### A bench laptop (Debian / Ubuntu example)

The page needs nothing but a browser. The bench tools need Python 3 with `pyserial`, the serial port, and — once per checkout — the precompiled foxlib set, which is build output (gitignored; CI builds it for the hosted page) and so is missing from a fresh clone:

```
sudo apt install python3-serial            # or: pip install pyserial
sudo usermod -aG dialout $USER             # the serial port; log out and in once
python3 tools/build_mpy.py                 # fetches CircuitPython's mpy-cross, writes firmware/mpy/<major>/
python3 tools/hw_smoke.py --port /dev/ttyACM0 --board esp32s3 --yes-antenna --mpy --payload --checkpoint \
    --record tests/fixtures/bench/seeed_xiao_esp32s3-net-$(date +%F).json --report s3.json
```

`--mpy` without the set stops with "no precompiled set for CircuitPython 10.x": run `build_mpy.py` and try again. `--payload` / `--checkpoint` use the laptop's Wi-Fi (NetworkManager here, `netsh wlan` on Windows) and take it off the network while a checkpoint fox is visited. A foxlib-c board (`--board picofox-foxlibc`, `esp32c3-foxlibc`, …) takes the same command without `--mpy`: the firmware is the library. The whole bench procedure is `docs/bench-runbook.md`.

Reading the code: `CONTRIBUTING.md` opens with a map — which three to five files to read, in order, for each thing you might have come to do.

## Resources and attributions

- **AI6YM PicoFox** — hardware and vendor firmware © Giorgi Enterprises LLC dba AI6YM.radio, CC BY-NC-SA 4.0. Nothing of it is in this repository: the `drive` family writes the files that firmware reads, and `foxlib-c` was written from the published schematic and datasheets (`docs/picofox.md`) and credits the design.
- **Template lineage** — the runners under `firmware/templates/` descend from earlier GPL-3.0 fox firmware (the rot13labs fox via the 2024 CircuitPython port, building on YAFB by KN4CK) and keep their lineage notices. foxlib's own modules and all of foxlib-c are new work under the same licence.
- **CircuitPython** (Adafruit, MIT) runs the `foxlib` family; the page flashes the build the user downloads from circuitpython.org and never ships one.
- **esptool-js** 0.7.0 (Espressif, Apache-2.0) in `flasher/`; **FatFs** R0.16 (ChaN) in `firmware/foxlib-c/`; the **Raspberry Pi Pico SDK** and **TinyUSB** (BSD-3-Clause / MIT) and **ESP-IDF** (Apache-2.0) linked into the built firmware images, not in the repository.
- **Atkinson Hyperlegible** (Braille Institute of America) and **Spline Sans Mono** (Sorkin Type), SIL OFL 1.1 — the page's typefaces.
- **NiceRF SA868 / SA818** and the **Seeed XIAO** boards are described from their published documentation; the descriptors under `hardware/` say what each was taken from.

## Licensing

Three pieces, three licences: the page **GPL-2.0-only** (`LICENSE`), everything under `firmware/` — foxlib and foxlib-c — **GPL-3.0-or-later** (`firmware/LICENSE`), the flasher under `flasher/` **Apache-2.0** (`flasher/LICENSE`). What each bundles (esptool-js, FatFs, the Pico SDK and TinyUSB in the built UF2, ESP-IDF in the ESP32 images) and what is deliberately *not* here (the PicoFox hardware and vendor firmware, CC BY-NC-SA 4.0) is listed in `LICENSES.md`.