# Validating a fox — the procedure, from a fresh board to a hardware-log row

The short, do-this-in-order page. `docs/bench-runbook.md` is the long one
(the queue, every template's tick-list, the open questions); this is the
procedure a tester follows for one board, with the commands for Linux and
Windows side by side and what each step should print. Nothing here needs
the repository's tests; the page and two scripts do it.

What a validation produces: a **diagnostics report** (JSON, from the page or
`tools/hw_smoke.py`), a line in `docs/hardware-log.md` made from it by
`tools/session_close.py`, and the target in the template's `boards_tested`.
That row is what moves a target from *experimental* to *stable*.

## 0. The bench

- A laptop with Chrome or Edge (the page) and Python 3 with `pyserial` (the
  scripts). Windows: a virtual environment, activated, and `python` — the
  `py` launcher ignores the venv, and a `python3` that opens a "how do you
  want to open this file" dialog is not an interpreter at all. Linux: the
  user in `dialout`.
- The page: https://lc-linkous.github.io/fox-bench/ (or `python -m http.server`
  in a checkout). Board tab → *Show experimental targets* if the target is
  one.
- Ports: Linux `ls -l /dev/serial/by-id/`; Windows
  `python -m serial.tools.list_ports -v` — an ESP32's USB serial is its MAC
  (the `uid` in its banner), so the C6 with `uid=10bda3b07fd8` is the port
  with `SER=10BDA3B07FD8`. COM numbers change on replug; check again after
  one.
- Nothing else on a port while the page or a script uses it: no terminal,
  no second tab connected to the same board.
- A phone: its Wi-Fi list for the Wi-Fi beacons, a BLE scanner app (nRF
  Connect or the like) for the BLE ones.

## 1. Firmware on the board

| board kind | what goes on | how |
|---|---|---|
| CircuitPython fox (`esp32c6`, `esp32s3`, `esp32c5`, `nrf52840`, `esp32c3` BLE-only, `seeed_xiao_esp32c3` + SA868) | CircuitPython 10.3.x | Board tab → the CircuitPython card: download the build it names, flash (ESP32: the page flashes it; nRF: copy the UF2 to the bootloader drive). The `CIRCUITPY` drive appears. |
| console-configured fox (`esp32c3-foxlibc`, `esp32c6-foxlibc`, `esp32c5-foxlibc`, `esp32s3-foxlibc`) | fox-bench's C firmware, `foxbench-<chip>.bin` | Board tab → **Console-configured fox** → the chip → Connect → the firmware card → *Fetch from this site* → Flash (~20 s on the C3, ~10 s on the others). Connect again; the first boot formats SPIFFS, so give the banner ~10 s. No drive appears: that is right. |
| PicoFox | fox-bench's UF2, or the vendor's | Board tab → the PicoFox card: BOOTSEL, drag the UF2 (or *Fetch from this site* → copy). |

The Connection card shows the firmware version and a tag when the site
builds a newer one. A board on an older firmware is still a valid test of
that firmware — the row records the version.

## 2. Deploy a template from the page

Behavior tab → the template. ID → the callsign (the fox stays silent with
the placeholder). Payload tab for what it transmits. Deploy tab → tick **Set
the board clock** (it is remembered) → Deploy.

What to read in the log:

```
> clock 2026-12-22T11:43:14          ← the clock went over (console foxes; the REPL path writes rtc.RTC)
> put fox.json 695 … ok size=695 crc32=…
reload: console
FOX template=ble-beacon/1.0.2 foxlib=c-0.1.21 board=esp32c3-foxlibc uid=… cfg=ok radio=ok id=set … clock=2026-12-22T11:43:17 mem=35956
cycle 0
ble up: KY4ZR DECOY DECOY KY4ZR (F2:B0:00:00:00:07) for 14 s
```

`cfg=ok` (or `cfg=partial(section)`: accepted, not run by this firmware —
expected on the C firmware for the contest sections), `radio=ok`, `id=set`,
a `clock=` that is not `unset`, and the `<kind> up:` line each cycle. A
console fox that changes radio family (Wi-Fi ↔ BLE) prints `the radio
family changed: restarting …` and comes back with a fresh banner: also
expected.

## 3. Run diagnostics

Bench tab → **Run diagnostics**. Eight steps on a network fox (identify,
files, fox.json, boot banner, health, scan, radio up for 2 s, running
again), nine on an FM fox (battery). All `pass`, then **Save report** —
`diag-<board>-<uid>-<date>.json`. A `fail` with its text is the finding;
the report still saves.

Then the one thing the page cannot do: **look for the fox on the air.**

| kind | where | what proves it |
|---|---|---|
| `wifi-beacon`, `checkpoint` | the laptop's or phone's Wi-Fi list | the name, and the BSSID = the configured MAC when the list shows it |
| `ble-beacon`, `puzzle-beacon` | a BLE scanner app | the name, an address that is the configured MAC with its top bits set (`F2:…` stays `F2`, `02:…` shows as `C2:…`), manufacturer data `4C 00 02 15 …` |
| `wifi-probe` | the sniffer board (§4) | probe requests from the fox's MAC carrying the name |
| FM templates | a handheld on the frequency | Morse ID heard; `hw_smoke.py --yes-antenna` keys for 1 s per template |

Write what you saw into the note of the row (§5): the report cannot know.

## 4. `wifi-probe`: the sniffer

A probing station leaves nothing a phone can show. A second CircuitPython
board runs `tools/sniffer/code.py` and prints every probe request it hears;
`hw_smoke.py --sniffer` reads it while the fox runs. Two boards, two ports.

```
# the sniffer, once (a CircuitPython board: it has a CIRCUITPY drive; 10.3 or later)
python3 tools/sniffer/put.py /dev/ttyACM0                 # Windows: python tools\sniffer\put.py COM25
# expected: {"t":"hello","role":"sniffer","proto":1,"channels":[1,6,11]}  then  sniffer running on …

# the fox: wifi-probe only, a 30 s window (the sniffer hops 1/6/11 every half second; the fox probes every 2 s)
python3 tools/hw_smoke.py --port /dev/ttyACM1 --sniffer /dev/ttyACM0 --board esp32c6-foxlibc \
    --call "W1ABC FOX DE W1ABC" --yes-antenna --templates wifi-probe --observe 30 \
    --record c6-probe-rec.json --report c6-probe.json
# Windows: python tools\hw_smoke.py --port COM26 --sniffer COM25 --board esp32c6-foxlibc --call "…" --yes-antenna --templates wifi-probe --observe 30 --record c6-probe-rec.json --report c6-probe.json
```

Expected:

```
sniffer on COM25: hello {'t': 'hello', 'role': 'sniffer', …}
== wifi-probe
  FOX template=wifi-probe/1.0.1 … net=wifi-probe … mac=F2:B0:00:00:00:05 clock=2026-12-22T10:41:45 mem=151276
  sniffer: 12 probe(s) from f2:b0:00:00:00:05, 12 with SSID 'W1ABC FOX DE W1ABC', 3 from others
  while running: wifi-probe: 8 round(s) of probe requests | …
template       ok    boot s  import   free B   rssi key
wifi-probe     ok    …
```

`wifi-probe` passes only when a probe from the fox's MAC carried the name.
Reading a failure: `no hello line` → the sniffer board is not running
`code.py` (put.py again; "no REPL prompt" = that port is not a CircuitPython
board). `0 from others` while a phone's Wi-Fi settings page is open next to
it → the sniffer hears nothing. Others seen, the fox not → the fox is not
sending: a real finding. `not a foxlib-c console on COMnn` → wrong port for
the fox (ports move on replug).

`hw_smoke.py` can also run any template list without a sniffer
(`--templates all`, `--payload`, `--checkpoint` for the network-fox payloads:
`docs/bench-runbook.md`). A `--record` from a run where every template
passed is a fixture for CI (`tools/replay_check.py`).

## 5. Close the session: the row

```
python3 tools/session_close.py diag-esp32c6-foxlibc-b07fd8-2026-12-22.json --page 0.18.44 \
    --note "SSID seen in the laptop's Wi-Fi list with the configured MAC"      # preview
python3 tools/session_close.py … --apply                                     # writes the row and boards_tested
python3 tools/bench_queue.py --check                                          # what the queue now says
```

The row's firmware column comes from the report (`foxlib 1.11.4,
CircuitPython 10.3.2` or `foxlib-c 0.1.21`); the note is yours — what was on
the air and how you know. Commit `docs/hardware-log.md` and the template's
`template.json`; a report itself goes to the maintainer by message, not
into the repository. Testers without a checkout: send the report and the
note, the row is written from them.

A target becomes **stable** when a row backs it (`README.md`, "Families
and boards"); the console-configured targets flip together once the five
network templates run in C (`docs/foxlib-c-esp32-plan.md` §6).

## 6. What is not a failure

- `W (…) phy_init: failed to load RF calibration data` once after a full
  erase: the chip calibrates and stores it.
- `SPIFFS: mount failed, -10025. formatting...` on the first boot of a C
  firmware: the file system is being made; the banner follows.
- `cfg=partial(payload)` on a console fox: the section is accepted and not
  run by this firmware (the plan says when).
- `clock=unset` after a power cycle: no board keeps the clock without
  power; deploy sets it again.
- `(rc)` after the clock: the board came through a deep sleep on its RC
  oscillator (0.1–1 % drift; runbook, "Time on the boards").
- A `MemoryError` at `import` on a CircuitPython XIAO C3 running a network
  fox from source: the C3 needs the precompiled set (`--mpy`, or the page's
  default when a set exists for that CircuitPython major).
