#!/usr/bin/env python3
"""hw_smoke.py — the regression test the simulator cannot give you: a real board.

    pip install pyserial
    python3 tools/hw_smoke.py --port /dev/ttyACM0 --call "W1ABC FOX DE W1ABC" --yes-antenna
    python3 tools/hw_smoke.py --templates morse-songs,popcorn --key-seconds 0     # no keying

For each template it deploys the same set the page would (foxlib once,
then code.py + defaults.json + fox.json built from the template defaults
with your callsign and frequency), soft-reboots, reads the FOX banner,
watches the fox run for a few seconds, then stops it and runs the bench
actions (import time and free memory, probe, RSSI, battery, a short key
test). It writes a JSON report and prints a table. Run it on a new board,
a new CircuitPython build, or before changing foxlib, and diff the reports.

What is on the board before (code.py, fox.json, defaults.json) is read
first and put back at the end unless --no-restore. foxlib stays updated.

--sniffer PORT is a second board running tools/sniffer/code.py. For
wifi-probe (the one template a phone cannot verify) the script reads the
sniffer while the fox runs and counts probe requests from the fox's MAC
carrying its SSID; the template passes only if it saw at least one.

--record FILE writes every REPL exchange of the run (each command and the
board's reply, each soft reboot and its boot text, each listen window) to
a JSON file. firmware/sim/pty_board.py --replay FILE then answers from it,
so the same run can be repeated in CI without the board: a bench finding
becomes a regression test. See docs/bench-runbook.md.

--payload and --checkpoint make this computer the hunter's phone, through
NetworkManager (nmcli, Linux) or netsh wlan (Windows). --payload scans while each Wi-Fi fox runs
and requires its name on the air (BSSID, signal and channel go into the
report; BLE is left to nRF Connect). --checkpoint joins a checkpoint fox's
network, asks its captive DNS, GETs the sign-in page, hands in --find-call,
leaves, and once the fox is stopped reads finds.csv back and requires the
row (a finds.csv that was not there before is removed again). The computer
has no internet while it is on the fox. On a machine with neither (macOS),
join the network by hand and run --portal-only.

A foxlib-c board (--board picofox-foxlibc, esp32c3-foxlibc, …) has no REPL:
the script talks to its serial console instead (PROTOCOL.md, "Files over the
console"). The phases are the same — identify by `version`/`uid`, save the
files on the fox with `get`, for each template `put` defaults.json and
fox.json (the fox reloads by itself and prints its banner), watch, bench
(`key`, and `scan`/`health` on the ESP32s, `status` on the PicoFox), then
`put` the saved files back. --record keeps every console exchange, and the
pty board replays those too. Nothing is installed: the firmware is foxlib.

It transmits (briefly) unless --key-seconds 0, and every template keys
the module within seconds of its reboot: connect an antenna or a dummy
load, and pass --yes-antenna to say you did.

SPDX-License-Identifier: GPL-2.0-only
"""
import argparse, base64, binascii, glob, json, os, re, sys, time, zlib
from datetime import datetime

try:
    import serial, serial.tools.list_ports
except ImportError:
    sys.exit("pip install pyserial")

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
PLACEHOLDER_CALL = "N0CALL DECOY DECOY N0CALL"   # nobody's callsign: the fox stays silent (id=unset)
RECORD_CALL = "W1ABC FOX DE W1ABC"     # what a recording carries instead of the run's callsign (tests/fixtures are public)
_SCAN_ITEM = re.compile(r"^(-\d+)( ch\d+)? (\S.*)$")   # one radio.scan() entry: "-38 name" / "-65 ch36 name" (foxlib 1.11.3, Wi-Fi) / "-42 AA:BB:CC:DD:EE:FF"; a line is " | "-joined


def deep_merge(base, over):
    """`over` on top of `base`, dict by dict (a list or scalar in `over` replaces); neither is changed."""
    out = json.loads(json.dumps(base))
    for k, v in over.items():
        out[k] = deep_merge(out[k], v) if isinstance(v, dict) and isinstance(out.get(k), dict) else json.loads(json.dumps(v))
    return out


def scrub_recording(exchanges, args, call):
    """A recording is committed to a public repo: the run's callsign becomes RECORD_CALL everywhere (commands, replies,
    args), and every scan line -- the networks and BLE addresses around the bench -- keeps its signal levels but names
    its neighbours neighbour-1, neighbour-2 ... (a line is a scan line when every " | " item is "-<dBm> <name>").
    Returns a short note of what was done."""
    n_call = n_scan = 0
    if call and "N0CALL" in call:
        call = None      # the placeholder is nobody's callsign; replacing it would make the replay expect id=set from a run that recorded id=unset

    def scrub_line(line):
        nonlocal n_scan
        items = line.strip().split(" | ")
        ms = [_SCAN_ITEM.match(i) for i in items]
        if not items or not all(ms):
            return line
        n_scan += len(items)
        return " | ".join("%s%s neighbour-%d" % (m.group(1), m.group(2) or "", k + 1) for k, m in enumerate(ms))   # the channel stays: it says which band

    def scrub_text(t):
        nonlocal n_call
        if call and call != RECORD_CALL and call in t:
            n_call += t.count(call)
            t = t.replace(call, RECORD_CALL)
        return "\n".join(scrub_line(l) for l in t.split("\n"))

    def scrub_console_get(e):
        """A console `get` reply carries the file as base64: the callsign inside it is not text to scrub_text. Decode,
        scrub, re-encode, and put the new size and crc32 on the header line and on the `put` of the same path (the
        replay's own put sends the scrubbed file, so the recorded reply must match it)."""
        nonlocal n_call
        lines = e["out"].split("\n")
        if not lines or not lines[0].startswith("size="): return None
        body = "".join(l for l in lines[1:] if l not in (".", "ok"))
        try: raw = base64.b64decode(body)
        except (ValueError, binascii.Error): return None
        if not (call and call.encode() in raw): return None
        n_call += raw.count(call.encode()); raw = raw.replace(call.encode(), RECORD_CALL.encode())
        b64 = base64.b64encode(raw).decode(); size, crc = len(raw), "%08x" % (zlib.crc32(raw) & 0xffffffff)
        e["out"] = "\n".join(["size=%d crc32=%s" % (size, crc)] + [b64[i:i + 76] for i in range(0, len(b64), 76)] + [".", "ok"])
        return size, crc

    refit = {}
    for e in exchanges:
        if e.get("kind") == "con" and str(e.get("cmd", "")).startswith("get ") and isinstance(e.get("out"), str):
            r = scrub_console_get(e)
            if r: refit[e["cmd"][4:]] = r
        for k in ("cmd", "out", "err"):
            if isinstance(e.get(k), str):
                e[k] = scrub_text(e[k])
    for e in exchanges:
        if e.get("kind") == "put" and e.get("path") in refit:
            e["size"], e["crc"] = refit[e["path"]]; e["out"] = "ok size=%d crc32=%s" % refit[e["path"]]
    if call and args.get("call") and args["call"] != RECORD_CALL:
        args["call"] = RECORD_CALL
    if call and isinstance(args.get("fox"), dict):
        args["fox"] = json.loads(scrub_text(json.dumps(args["fox"])))
    return "%d callsign mention(s) replaced, %d scan neighbour(s) renamed" % (n_call, n_scan)


TRACE_MARK = "# fox-bench: trace the boot"        # the settings.toml the page's Deploy writes too (js/ui/deploy.js)
TRACE_TOML = TRACE_MARK + " (foxlib/netfox.py prints every init step before the banner). Remove this file, or untick \"Trace the boot\" on Deploy, to stop it.\nFOX_TRACE = 1\n"

ANSI = re.compile(rb"\x1b\][^\x07\x1b]*(?:\x07|\x1b\\)|\x1b\[[0-9;?]*[ -/]*[@-~]")


# ---------------------------------------------------------------- raw REPL (mirrors js/device/repl-link.js, PROTOCOL.md)
class Repl:
    def __init__(self, port, verbose=False, record=None):
        self.s = serial.Serial(port, 115200, timeout=0.05)
        self.verbose = verbose
        self.in_raw = False
        self.buf = b""
        self.record = record   # list the exchanges are appended to, or None
        self.t0 = time.monotonic()

    def _rec(self, kind, **kw):
        if self.record is not None and not getattr(self, "_rec_paused", False):
            self.record.append({"t": round(time.monotonic() - self.t0, 3), "kind": kind, **kw})

    def _read_until(self, marker, timeout):
        """Returns the bytes before `marker`; what follows stays in self.buf for the next call."""
        t0 = time.monotonic()
        while True:
            i = self.buf.find(marker)
            if i >= 0:
                before, self.buf = self.buf[:i], self.buf[i + len(marker):]
                return before
            if time.monotonic() - t0 > timeout:
                raise TimeoutError("timeout waiting for %r; got %r" % (marker, self.buf[-120:]))
            self.buf += self.s.read(256)

    def _flush(self):
        self.buf = b""; self.s.reset_input_buffer()

    def wait_port(self, timeout=60):
        """A board that deep-sleeps takes its console port away and brings it back at the next wake: wait for it, then
        reopen. Nothing to do while the port still answers."""
        port = self.s.port
        try:
            self.s.write(b"\x03"); self.s.read(1); return
        except (serial.SerialException, OSError):
            pass
        try: self.s.close()
        except Exception: pass
        t0 = time.monotonic()
        while True:
            try:
                self.s = self._open(port, self.picofox); break
            except (serial.SerialException, OSError):
                if time.monotonic() - t0 > timeout: sys.exit("the port did not come back within %d s (%s): the fox is still asleep, or the pack cut its power -- replug and run again" % (timeout, port))
                time.sleep(0.5)
        self.in_raw = False; self.buf = b""
        time.sleep(0.5)

    def interrupt(self):
        self._flush()
        for attempt in range(4):
            for seq in (b"\r\x03\x03", b"\r", b"\r\x02"):
                self.s.write(seq)
                try:
                    self._read_until(b">>> ", 2.5); self.in_raw = False; return
                except TimeoutError:
                    pass
            time.sleep(0.5)
        raise RuntimeError("no REPL prompt — is this a CircuitPython board? (replug without holding B)")

    def enter_raw(self):
        if self.in_raw: return
        self._flush(); self.s.write(b"\r\x01")
        self._read_until(b"raw REPL; CTRL-B to exit\r\n>", 3); self.in_raw = True

    def exit_raw(self):
        if not self.in_raw: return
        self.s.write(b"\r\x02")
        try: self._read_until(b">>> ", 2)
        except TimeoutError: pass
        self.in_raw = False

    def exec(self, code, timeout=10, soft=False):
        self.enter_raw()
        self._flush()
        data = code.encode()
        for i in range(0, len(data), 128):
            self.s.write(data[i:i + 128]); time.sleep(0.008)
        self.s.write(b"\x04")
        self._read_until(b"OK", 3)
        out = self._read_until(b"\x04", timeout)
        err = self._read_until(b"\x04", 3)
        try: self._read_until(b">", 2)
        except TimeoutError: pass
        out, err = out.decode(errors="replace"), err.decode(errors="replace")
        self._rec("exec", cmd=code, out=out.replace("\r\n", "\n"), err=err.replace("\r\n", "\n"))   # bare newlines in the file; the replayer puts \r\n back
        if self.verbose: print("    >", code.splitlines()[0][:70], "->", (out.strip() or err.strip())[:70])
        if err and not soft: raise RuntimeError(err.strip().splitlines()[-1] if err.strip() else err)
        return out

    def reboot_and_capture(self, until=rb"^FOX ", timeout=20):
        self.exit_raw(); self._flush(); self.s.write(b"\x04")
        buf = b""; t0 = time.monotonic()
        while time.monotonic() - t0 < timeout:
            buf += self.s.read(1024)
            if re.search(until, buf, re.M):
                time.sleep(0.3); buf += self.s.read(4096); break
            if re.search(rb"Traceback|Error:", buf) and re.search(rb"Press any key|Code done running", buf): break
            if re.search(rb"You are in safe mode", buf) and re.search(rb"Press any key", buf): break   # code.py did not run
        text = ANSI.sub(b"", buf).replace(b"\r", b"").decode(errors="replace")
        self._rec("reboot", out=text)
        return text

    def hard_reset(self, until=rb"^FOX ", timeout=20):
        """microcontroller.reset() -- the way out of safe mode (a soft reboot stays in it) -- then the port back (it
        re-enumerates on most boards) and the boot captured like reboot_and_capture. The reset is one exec that never
        answers; the capture after it is a recorded reboot, so a replay serves it."""
        port = self.s.port
        self.interrupt()              # the safe-mode prompt gives the REPL on any key
        self.enter_raw(); self.s.write(b"import microcontroller\nmicrocontroller.reset()\x04"); self.s.flush()
        self._rec("exec", cmd="import microcontroller\nmicrocontroller.reset()", out="", err="")
        time.sleep(0.8)
        try: self.s.close()
        except Exception: pass
        t0 = time.monotonic()
        while True:
            try:
                self.s = serial.Serial(port, 115200, timeout=0.05); break
            except (serial.SerialException, OSError):
                if time.monotonic() - t0 > timeout: sys.exit("the port did not come back within %d s of the reset (%s): replug the board and run again" % (timeout, port))
                time.sleep(0.5)
        self.in_raw = False; self.buf = b""
        self.s.write(b"\x02\x04")    # nothing to a board already running code.py; a replay's pty board (still in raw mode) boots on it
        buf = b""; t0 = time.monotonic()
        while time.monotonic() - t0 < timeout:
            buf += self.s.read(1024)
            if re.search(until, buf, re.M):
                time.sleep(0.3); buf += self.s.read(4096); break
            if re.search(rb"Press any key|Code done running", buf) and re.search(rb"Traceback|Error:|safe mode", buf): break
        text = ANSI.sub(b"", buf).replace(b"\r", b"").decode(errors="replace")
        self._rec("reboot", out=text)
        return text

    def listen(self, seconds):
        buf = self.buf; self.buf = b""; t0 = time.monotonic()
        while time.monotonic() - t0 < seconds:
            buf += self.s.read(1024)
        text = ANSI.sub(b"", buf).replace(b"\r", b"").decode(errors="replace")
        self._rec("listen", seconds=seconds, out=text)
        return text

    # ---- files
    def read_file(self, path):
        out = self.exec("try:\n f=open(%r,'rb')\nexcept OSError:\n print('__MISSING__')\nelse:\n while True:\n  b=f.read(512)\n  if not b: break\n  print(''.join('%%02x'%%c for c in b), end='')\n f.close()\n" % path, timeout=30)
        return None if out.startswith("__MISSING__") else bytes.fromhex(out.strip())

    def write_file(self, path, data):
        if isinstance(data, str): data = data.encode()
        # a Windows checkout (core.autocrlf) hands over CRLF source: the board gets LF, as the page deploys it, so a
        # recording made there replays against a Linux checkout (and the files on the board are the same bytes either way)
        if path.endswith((".py", ".json", ".txt")) and b"\r\n" in data: data = data.replace(b"\r\n", b"\n")
        # a recording keeps one line per file (recording format 2: path, size, crc), not the chunks of its bytes: those
        # change with every foxlib release and made a recording 70% dead weight; the replay answers them from what the
        # tool writes at replay time (firmware/sim/pty_board.py, Replay)
        self._rec_paused = True
        try:
            self.exec("f=open(%r,'wb')" % path)
            for i in range(0, len(data), 384):
                self.exec("f.write(%r)" % data[i:i + 384])
            self.exec("f.close()")
            out = self.exec("import os, binascii\nc=0\nf=open(%r,'rb')\nwhile True:\n b=f.read(512)\n if not b: break\n c=binascii.crc32(b,c)\nf.close()\nprint(os.stat(%r)[6], c)\n" % (path, path))
        finally:
            self._rec_paused = False
        size, crc = (int(x) for x in out.split())
        if size != len(data) or crc != zlib.crc32(data):
            raise RuntimeError("%s: verify failed (size %d/%d crc %x/%x)" % (path, size, len(data), crc, zlib.crc32(data)))
        self._rec("write", path=path, size=size, crc="%08x" % crc)

    def mkdir(self, path):
        self.exec("import os\ntry:\n os.mkdir(%r)\nexcept OSError:\n pass\n" % path)

    def listdir(self, path=""):
        out = self.exec("import os\nfor n in os.listdir(%r):\n try:\n  s=os.stat(%r+n); print(n, s[6], 'd' if s[0] & 0x4000 else 'f')\n except Exception:\n  print(n, -1, '?')\n" % (path or "/", path + "/" if path else ""))
        return {l.split()[0]: int(l.split()[1]) for l in out.strip().splitlines() if l.strip()}


class Sniffer:
    """Reads tools/sniffer/code.py's line-JSON from a port and counts probe requests."""
    def __init__(self, port):
        self.s = serial.Serial(port, 115200, timeout=0.05)
        self.buf = b""
        self.hello = None
        # code.py says hello once, at boot: a soft reboot (Ctrl-C, Ctrl-D over the REPL) gets a fresh one and a clean
        # start, instead of hoping the board happened to boot in the last 3 s
        try: self.s.write(b"\x03\x03"); time.sleep(0.3); self.s.write(b"\x04")
        except serial.SerialException: pass
        t0 = time.monotonic()
        while time.monotonic() - t0 < 8 and not self.hello:
            for o in self._lines():
                if o.get("t") == "hello": self.hello = o
        self.s.reset_input_buffer(); self.buf = b""

    def _lines(self):
        self.buf += self.s.read(4096)
        while b"\n" in self.buf:
            line, self.buf = self.buf.split(b"\n", 1)
            try: yield json.loads(line.strip().decode(errors="replace"))
            except ValueError: pass

    def watch(self, seconds, mac, ssid):
        """Listen for `seconds`; returns {"from_fox": n, "with_ssid": n, "others": n, "sample": [...]}"""
        mac = mac.lower(); r = {"from_fox": 0, "with_ssid": 0, "others": 0, "sample": []}
        t0 = time.monotonic()
        while time.monotonic() - t0 < seconds:
            for o in self._lines():
                if o.get("t") != "probe": continue
                if o.get("mac", "").lower() == mac:
                    r["from_fox"] += 1
                    if o.get("ssid") == ssid: r["with_ssid"] += 1
                    if len(r["sample"]) < 3: r["sample"].append({k: o.get(k) for k in ("ssid", "rssi", "ch")})
                else:
                    r["others"] += 1
        return r


# ---------------------------------------------------------------- the computer as a hunter's phone (--payload, --checkpoint)
PORTAL_IP = "192.168.4.1"          # what CircuitPython's access point hands out; the DHCP gateway is used when the host reports one
SMOKE_CON = "fox-bench-smoke"      # the NetworkManager connection profile the join makes and removes again


class HostWifi:
    """The computer's Wi-Fi as a hunter's phone: scan for the fox, join its open network, leave. Two backends, picked by
    the platform: NetworkManager's nmcli (Linux) and netsh wlan (Windows); macOS has neither, so there the network is
    joined by hand and --portal-only runs the checks. Nothing here touches the board: the REPL on the serial port keeps
    running while the laptop is on the fox's AP (and off the internet: an open network without a gateway takes the
    default route for as long as it lasts)."""

    def __init__(self, iface=None, record=None):
        import shutil, platform
        if platform.system() == "Windows" and shutil.which("netsh"):
            self.be = _Netsh(iface)
        elif shutil.which("nmcli"):
            self.be = _Nmcli(iface)
        else:
            raise SystemExit("--payload/--checkpoint drive the computer's Wi-Fi with NetworkManager's nmcli (Linux) or netsh wlan (Windows); neither is here. Join the fox's network by hand and run the portal check alone: python3 tools/hw_smoke.py --portal-only")
        self.iface = self.be.iface
        self.joined = False
        self.record = record     # the run's recording: every host-side result goes in as a {"kind": "host", "op", "result"} line

    def _rec(self, op, result):
        if self.record is not None:
            self.record.append({"kind": "host", "op": op, "result": result})
        return result

    def dns(self, server):
        return self._rec("dns", dns_query("captive.apple.com", server))

    def portal(self, host, code, call):
        try:
            return self._rec("portal", portal_visit(host, code, call))
        except OSError as e:
            self._rec("portal", {"error": str(e)[-160:]}); raise

    def scan(self, seconds, ssid=None, bssid=None):
        """Rescans until `ssid` (or `bssid`) is seen or `seconds` pass. Returns {"seen": bool, "bssid", "signal", "chan",
        "networks": n, "scans": n}: the fox's entry when it was seen, and how many networks were around it."""
        t0 = time.monotonic(); r = {"seen": False, "bssid": None, "signal": None, "chan": None, "networks": 0, "scans": 0}
        while True:
            rows = self.be.scan_rows()                      # [(ssid, BSSID upper, signal, channel)]
            r["scans"] += 1
            r["networks"] = max(r["networks"], len(rows))
            # the row whose BSSID is the one the banner gave, else any row with the name: NetworkManager keeps the
            # previous template's entry under the same name for a while, and that one carries the old MAC
            hit = next((x for x in rows if bssid and x[1] == bssid.upper()), None) or next((x for x in rows if ssid and x[0] == ssid), None)
            if hit:
                s, b, sig, ch = hit
                r.update(seen=True, bssid=b, signal=int(sig) if str(sig).isdigit() else sig, chan=ch); return self._rec("scan", r)
            if time.monotonic() - t0 > seconds: return self._rec("scan", r)
            time.sleep(1)

    def join(self, ssid, timeout=30, psk=""):
        """Joins the network `ssid` (open, or WPA2 with `psk`); returns the gateway the fox's DHCP handed out (the
        portal's address)."""
        try:
            self.be.connect(ssid, timeout, psk)
        except RuntimeError as e:
            self._rec("join", {"error": str(e)[-160:]}); raise
        self.joined = True
        t0 = time.monotonic(); gw = ""
        while time.monotonic() - t0 < timeout and not gw:
            gw = self.be.gateway()
            if not gw: time.sleep(0.5)
        return self._rec("join", gw or PORTAL_IP)

    def leave(self):
        """Disconnect and forget the network, so the computer does not go back to the fox on its own tomorrow."""
        if not self.joined: return
        self.joined = False
        try: self.be.disconnect()
        except RuntimeError: pass


def _run(argv, timeout=40):
    import subprocess
    p = subprocess.run(argv, capture_output=True, text=True, timeout=timeout, errors="replace")
    if p.returncode:
        raise RuntimeError("%s: %s" % (" ".join(argv[:4]), (p.stderr or p.stdout).strip()[-200:]))
    return p.stdout


class _Nmcli:
    """NetworkManager (Linux)."""

    def __init__(self, iface):
        if iface is None:
            for line in _run(["nmcli", "-t", "-f", "DEVICE,TYPE", "dev"]).splitlines():
                dev, _, kind = line.partition(":")
                if kind == "wifi":
                    iface = dev; break
        if not iface:
            raise SystemExit("no Wi-Fi device in `nmcli dev`; pass --wifi IFACE")
        self.iface = iface

    def scan_rows(self):
        try:
            out = _run(["nmcli", "-t", "-f", "SSID,BSSID,SIGNAL,CHAN", "dev", "wifi", "list", "ifname", self.iface, "--rescan", "yes"])
        except RuntimeError as e:
            if "running" not in str(e) and "busy" not in str(e).lower(): raise
            out = ""
        return parse_nmcli_list(out)

    def connect(self, ssid, timeout, psk=""):
        _run(["nmcli", "dev", "wifi", "connect", ssid] + (["password", psk] if psk else []) + ["ifname", self.iface, "name", SMOKE_CON], timeout=timeout + 10)

    def gateway(self):
        gw = ""
        for line in _run(["nmcli", "-t", "-f", "IP4.GATEWAY", "dev", "show", self.iface]).splitlines():
            gw = line.partition(":")[2].strip() or gw
        return gw

    def disconnect(self):
        for args in (("con", "down", SMOKE_CON), ("con", "delete", SMOKE_CON)):
            try: _run(["nmcli"] + list(args), timeout=15)
            except RuntimeError: pass


def parse_nmcli_list(out):
    """`nmcli -t -f SSID,BSSID,SIGNAL,CHAN dev wifi list` -> [(ssid, BSSID, signal, chan)]. nmcli escapes the colons in a
    BSSID as "\\:"; the SSID may hold anything but a bare ":"."""
    rows = []
    for line in out.splitlines():
        parts = re.split(r"(?<!\\):", line)
        if len(parts) < 4: continue
        rows.append((parts[0].replace("\\:", ":"), parts[1].replace("\\:", ":").upper(), parts[2], parts[3]))
    return rows


class _Netsh:
    """netsh wlan (Windows). Joining an open network needs a profile: a temporary one named SMOKE_CON is added, used and
    deleted again. netsh shows the adapter's last scan, which Windows refreshes every few seconds on its own; the scan
    loop in HostWifi.scan() asks again until the fox shows up."""

    def __init__(self, iface):
        if iface is None:
            m = re.search(r"^\s*Name\s*:\s*(.+?)\s*$", _run(["netsh", "wlan", "show", "interfaces"]), re.M)
            iface = m.group(1) if m else None
        if not iface:
            raise SystemExit("no Wi-Fi interface in `netsh wlan show interfaces`; pass --wifi NAME")
        self.iface = iface

    def scan_rows(self):
        return parse_netsh_networks(_run(["netsh", "wlan", "show", "networks", "mode=bssid", "interface=" + self.iface]))

    def connect(self, ssid, timeout, psk=""):
        import tempfile
        xml = netsh_open_profile(SMOKE_CON, ssid, psk)
        with tempfile.NamedTemporaryFile("w", suffix=".xml", delete=False, encoding="utf-8") as f:
            f.write(xml); path = f.name
        try:
            _run(["netsh", "wlan", "add", "profile", "filename=" + path, "interface=" + self.iface, "user=current"])
        finally:
            try: os.remove(path)
            except OSError: pass
        _run(["netsh", "wlan", "connect", "name=" + SMOKE_CON, "ssid=" + ssid, "interface=" + self.iface])
        t0 = time.monotonic()
        while time.monotonic() - t0 < timeout:
            st = _run(["netsh", "wlan", "show", "interfaces"])
            if re.search(r"^\s*State\s*:\s*connected", st, re.M | re.I) and ssid in st:
                return
            time.sleep(1)
        raise RuntimeError("netsh wlan connect %r: not connected after %d s" % (ssid, timeout))

    def gateway(self):
        m = re.search(r"Default Gateway\s*:\s*([0-9.]+)", _run(["netsh", "interface", "ip", "show", "config", "name=" + self.iface]))
        return m.group(1) if m else ""

    def disconnect(self):
        for args in (["netsh", "wlan", "disconnect", "interface=" + self.iface], ["netsh", "wlan", "delete", "profile", "name=" + SMOKE_CON, "interface=" + self.iface]):
            try: _run(args, timeout=15)
            except RuntimeError: pass


def parse_netsh_networks(out):
    """`netsh wlan show networks mode=bssid` -> [(ssid, BSSID, signal %, channel)], one row per BSSID."""
    rows, ssid, bssid, sig = [], None, None, None
    for line in out.splitlines():
        m = re.match(r"^\s*SSID \d+\s*:\s*(.*?)\s*$", line)
        if m:
            ssid = m.group(1); continue
        m = re.match(r"^\s*BSSID \d+\s*:\s*([0-9a-fA-F:]{17})", line)
        if m:
            bssid = m.group(1).upper(); sig = None; continue
        m = re.match(r"^\s*Signal\s*:\s*(\d+)%", line)
        if m:
            sig = m.group(1); continue
        m = re.match(r"^\s*Channel\s*:\s*(\d+)", line)
        if m and ssid is not None and bssid:
            rows.append((ssid, bssid, sig or "", m.group(1))); bssid = None
    return rows


def netsh_open_profile(name, ssid, psk=""):
    """A WLAN profile as `netsh wlan add profile` takes it (manual connection: never joined on its own): an open network,
    or WPA2-PSK/AES when `psk` is given."""
    from xml.sax.saxutils import escape
    sec = ("<authEncryption><authentication>WPA2PSK</authentication><encryption>AES</encryption><useOneX>false</useOneX></authEncryption>"
           "<sharedKey><keyType>passPhrase</keyType><protected>false</protected><keyMaterial>%s</keyMaterial></sharedKey>" % escape(psk)) if psk else \
          "<authEncryption><authentication>open</authentication><encryption>none</encryption><useOneX>false</useOneX></authEncryption>"
    return ('<?xml version="1.0"?>\n<WLANProfile xmlns="http://www.microsoft.com/networking/WLAN/profile/v1">'
            "<name>%s</name><SSIDConfig><SSID><hex>%s</hex><name>%s</name></SSID><nonBroadcast>false</nonBroadcast></SSIDConfig>"
            "<connectionType>ESS</connectionType><connectionMode>manual</connectionMode>"
            "<MSM><security>%s</security></MSM>"
            "</WLANProfile>\n") % (escape(name), ssid.encode("utf-8").hex().upper(), escape(ssid), sec)


class ReplayHost:
    """The host side of a recorded run (--host-from): scan, join, DNS and portal results come from the recording's
    "host" lines, in order, so a --payload/--checkpoint recording replays in CI without a Wi-Fi adapter
    (tools/replay_check.py passes this). The REPL side is the pty board's replay as usual."""
    def __init__(self, path):
        self.ex = [e for e in json.load(open(path))["exchanges"] if e.get("kind") == "host"]
        self.iface = "replay"; self.joined = False

    def _take(self, op):
        for i, e in enumerate(self.ex):
            if e["op"] == op:
                del self.ex[i]; return e["result"]
        raise RuntimeError("host %s: not in the recording (the run that made it did not do this)" % op)

    def scan(self, seconds, ssid=None, bssid=None):
        return self._take("scan")

    def join(self, ssid, timeout=30, psk=""):
        r = self._take("join")
        if isinstance(r, dict) and r.get("error"): raise RuntimeError(r["error"])
        self.joined = True; return r

    def leave(self):
        self.joined = False

    def dns(self, server):
        return self._take("dns")

    def portal(self, host, code, call):
        r = self._take("portal")
        if r.get("error"): raise OSError(r["error"])
        return r


def dns_query(name, server, timeout=3):
    """One A query for `name` straight at `server` (the fox's captive DNS), bypassing the host's resolver.
    Returns the dotted address in the first answer, or None."""
    import socket, struct, random
    q = struct.pack(">HHHHHH", random.randint(1, 0xFFFF), 0x0100, 1, 0, 0, 0)
    for part in name.strip(".").split("."):
        q += bytes([len(part)]) + part.encode()
    q += b"\x00" + struct.pack(">HH", 1, 1)
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM); s.settimeout(timeout)
    try:
        s.sendto(q, (server, 53)); ans, _ = s.recvfrom(512)
    except OSError:
        return None
    finally:
        s.close()
    return _dns_parse(q, ans)


def _dns_parse(q, ans):
    """The A record in the first answer of `ans` to query `q`, dotted; None when it is not one."""
    import struct
    if len(ans) < len(q) + 16 or ans[:2] != q[:2] or struct.unpack(">H", ans[6:8])[0] < 1: return None
    rr = ans[len(q):]                                   # the first RR: name (a pointer or labels), type, class, ttl, rdlength, rdata
    i = 0
    while i < len(rr) and rr[i] and not rr[i] & 0xC0: i += 1 + rr[i]
    i += 2 if i < len(rr) and rr[i] & 0xC0 else 1
    if len(rr) < i + 14 or struct.unpack(">H", rr[i:i + 2])[0] != 1: return None
    return ".".join(str(b) for b in rr[i + 10:i + 14])


def portal_visit(host, code, call, timeout=6):
    """What a phone does on the fox's network: GET the page, read the code, hand in a callsign. One connection per
    request (the fox closes each). Returns {"get": status, "code_seen", "form_seen", "post": status, "logged"}."""
    import http.client, urllib.parse
    r = {"get": None, "code_seen": False, "form_seen": False, "post": None, "logged": False}
    c = http.client.HTTPConnection(host, 80, timeout=timeout)
    c.request("GET", "/", headers={"Host": "captive.apple.com", "Connection": "close"})
    resp = c.getresponse(); body = resp.read().decode(errors="replace"); c.close()
    r["get"] = resp.status
    r["code_seen"] = bool(code) and (">%s<" % code) in body
    r["form_seen"] = "name=callsign" in body
    if not r["form_seen"]: return r
    data = urllib.parse.urlencode({"callsign": call})
    c = http.client.HTTPConnection(host, 80, timeout=timeout)
    c.request("POST", "/find", body=data, headers={"Host": host, "Content-Type": "application/x-www-form-urlencoded", "Content-Length": str(len(data)), "Connection": "close"})
    resp = c.getresponse(); body = resp.read().decode(errors="replace"); c.close()
    r["post"] = resp.status
    r["logged"] = ("Logged: <b>%s</b>" % call.upper()) in body
    return r


ROM_BOOT = re.compile(r"ESP-ROM:|rst:0x|entry 0x[0-9a-f]+|load:0x[0-9a-f]+,len:")   # an Espressif chip's ROM bootloader; the nRF/RP2040 print nothing


def safe_mode_reason(text):
    """The line after 'You are in safe mode because:' (CircuitPython's own wording), or the whole block's first words."""
    m = re.search(r"You are in safe mode because:\s*\n\s*(.+)", text)
    return m.group(1).strip() if m else "unknown reason"


def finds_rows(csv_text, call):
    """The finds.csv rows (dicts) whose callsign is `call`."""
    lines = [l for l in csv_text.replace("\r", "").split("\n") if l.strip()]
    if not lines: return []
    cols = lines[0].split(",")
    rows = [dict(zip(cols, l.split(","))) for l in lines[1:]]
    return [r for r in rows if r.get("callsign") == call.upper()]


def _num(x):
    """A number as it goes into a command: 1.0 -> 1, 0.5 -> 0.5. Keeps a recorded command's text equal to a replayed one."""
    return str(int(x)) if float(x) == int(x) else repr(float(x))


class Console:
    """A foxlib-c board's serial console (the PicoFox's second CDC port; the ESP32s' USB-Serial-JTAG port): one command
    per line, replies end with a line starting `ok` or `err:`; `get` answers `size= crc32=`, base64 lines, `.`, `ok`;
    `put <name> <size>` answers `send`, takes base64 lines and `.`, answers `ok size= crc32=`. A put of fox.json or
    defaults.json makes the fox reload and print a fresh FOX banner about a second later. Recorded the way Repl records:
    {"kind": "con", "cmd", "out"}, {"kind": "put", "path", "size", "crc", "out"}, {"kind": "banner", "out"},
    {"kind": "listen", "seconds", "out"}; firmware/sim/pty_board.py --replay answers a console recording in line mode."""
    def __init__(self, port, verbose=False, record=None, picofox=False):
        self.s = self._open(port, picofox)
        self.verbose = verbose
        self.buf = b""
        self.record = record
        self.t0 = time.monotonic()
        self.picofox = picofox
        self.opened = self._drain(1.5)   # a banner (the PicoFox prints one when DTR rises) and anything else the fox was saying: not a reply to anything

    @staticmethod
    def _open(port, picofox):
        """Open without touching the modem lines first: on an ESP32's USB-Serial-JTAG port DTR and RTS are the reset and
        boot controls esptool drives, and pyserial's default of raising both on open resets the chip (first C3 session:
        the fox printed its boot banner at every connect). The PicoFox wants DTR up — that is how it knows a terminal
        is there — so it gets it after the port is open."""
        s = serial.Serial()
        s.port = port; s.baudrate = 115200; s.timeout = 0.05
        s.dtr = False; s.rts = False
        s.open()
        if picofox:
            try: s.dtr = True
            except OSError: pass     # a pty (the fake) has no modem lines
        return s

    def _rec(self, kind, **kw):
        if self.record is not None:
            self.record.append({"t": round(time.monotonic() - self.t0, 3), "kind": kind, **kw})

    def _line(self, timeout):
        """The next line (without its newline), or None after `timeout` s of nothing."""
        t0 = time.monotonic()
        while True:
            i = self.buf.find(b"\n")
            if i >= 0:
                line, self.buf = self.buf[:i], self.buf[i + 1:]
                return ANSI.sub(b"", line).rstrip(b"\r").decode(errors="replace")
            if time.monotonic() - t0 > timeout: return None
            self.buf += self.s.read(256)

    def _drain(self, seconds=0.1):
        """Whatever the fox printed on its own (cycle lines, notes): kept for the listen windows' text."""
        t0 = time.monotonic(); out = []
        while time.monotonic() - t0 < seconds:
            l = self._line(seconds); 
            if l is None: break
            out.append(l)
        return out

    def cmd(self, line, timeout=10):
        """Send one command, collect the reply up to its `ok…` / `err:…` line; the reply text (lines joined by \\n,
        the terminal line included). Raises on `err:`."""
        self._drain(0.05)
        self.s.write(line.encode() + b"\r\n")
        lines = []; t0 = time.monotonic()
        while True:
            l = self._line(max(0.1, timeout - (time.monotonic() - t0)))
            if l is None: raise TimeoutError("%r: no ok/err within %s s; got %r" % (line, timeout, lines[-3:]))
            if l.strip() == line.strip() and not lines: continue      # a console that echoes
            if not lines and (l.startswith("FOX ") or l.startswith("  ") or l.startswith("**") or l.startswith("initializing")): continue   # the fox talking on its own (a banner the DTR raised, a note) ahead of the reply
            lines.append(l)
            if l.startswith("ok") or l.startswith("err:"): break
        out = "\n".join(lines)
        self._rec("con", cmd=line, out=out)
        if self.verbose: print("    >", line[:60], "->", lines[-1][:70])
        if lines[-1].startswith("err:"): raise RuntimeError("%s: %s" % (line, lines[-1]))
        return out

    def listen(self, seconds):
        buf = []; t0 = time.monotonic()
        while time.monotonic() - t0 < seconds:
            l = self._line(0.2)
            if l is not None: buf.append(l)
        text = "\n".join(buf) + ("\n" if buf else "")
        self._rec("listen", seconds=seconds, out=text)
        return text

    def wait_banner(self, timeout=20):
        """The FOX banner the fox prints after a reload (or at boot); the text up to and a little past it."""
        buf = []; t0 = time.monotonic(); seen = False
        while time.monotonic() - t0 < timeout:
            l = self._line(0.2)
            if l is None:
                if seen: break
                continue
            buf.append(l)
            if l.startswith("FOX "): seen = True; t0 = time.monotonic() - timeout + 0.6   # a few more lines (notes, cycle 0), then done
        text = "\n".join(buf) + ("\n" if buf else "")
        self._rec("banner", out=text)
        return text

    def wait_port(self, timeout=60):
        """An ESP32 fox in deep sleep takes its USB console away; wait for the port to come back and reopen it."""
        port = self.s.port
        try:
            self.s.write(b"\r\n"); self.s.read(1); return
        except (serial.SerialException, OSError):
            pass
        try: self.s.close()
        except Exception: pass
        t0 = time.monotonic()
        while True:
            try:
                self.s = serial.Serial(port, 115200, timeout=0.05); break
            except (serial.SerialException, OSError):
                if time.monotonic() - t0 > timeout: sys.exit("the port did not come back within %d s (%s): the fox is still asleep, or the pack cut its power -- replug and run again" % (timeout, port))
                time.sleep(0.5)
        self.buf = b""; time.sleep(0.5)

    # ---- files over the console
    def read_file(self, name):
        """The file's bytes, or None when the fox has no such file."""
        try:
            out = self.cmd("get " + name, timeout=30)
        except RuntimeError as e:
            if "no such file" in str(e): return None
            raise
        lines = out.split("\n")
        m = re.match(r"size=(\d+) crc32=([0-9a-f]{8})", lines[0])
        if not m: raise RuntimeError("get %s: unexpected first line %r" % (name, lines[0]))
        body = lines[1:]
        if "." in body: body = body[:body.index(".")]
        import base64
        data = base64.b64decode("".join(body))
        if len(data) != int(m.group(1)) or "%08x" % (zlib.crc32(data) & 0xffffffff) != m.group(2):
            raise RuntimeError("get %s: %d bytes crc %08x, the fox said size=%s crc32=%s" % (name, len(data), zlib.crc32(data) & 0xffffffff, m.group(1), m.group(2)))
        return data

    def write_file(self, name, data):
        """`put`: the base64 body in 76-column lines, the fox's `ok size= crc32=` checked against what was sent."""
        import base64
        if isinstance(data, str): data = data.encode()
        data = data.replace(b"\r\n", b"\n")
        crc = zlib.crc32(data) & 0xffffffff
        self._drain(0.05)
        self.s.write(("put %s %d\r\n" % (name, len(data))).encode())
        l = self._line(5)
        while l is not None and l.strip() == ("put %s %d" % (name, len(data))): l = self._line(5)
        if l != "send": raise RuntimeError("put %s: expected 'send', got %r" % (name, l))
        b64 = base64.b64encode(data).decode()
        for i in range(0, len(b64), 76):
            self.s.write(b64[i:i + 76].encode() + b"\r\n")
        self.s.write(b".\r\n")
        lines = []; t0 = time.monotonic()
        while True:
            l = self._line(max(0.1, 15 - (time.monotonic() - t0)))
            if l is None: raise TimeoutError("put %s: no ok/err after the body; got %r" % (name, lines[-3:]))
            if re.match(r"^[A-Za-z0-9+/=]{1,76}$", l) or l == ".": continue   # a console that echoes the body
            lines.append(l)
            if l.startswith("ok") or l.startswith("err:"): break
        self._rec("put", path=name, size=len(data), crc="%08x" % crc, out=lines[-1])
        if self.verbose: print("    > put", name, len(data), "->", lines[-1][:70])
        m = re.match(r"ok size=(\d+) crc32=([0-9a-f]{8})", lines[-1])
        if not m: raise RuntimeError("put %s: %s" % (name, lines[-1]))
        if int(m.group(1)) != len(data) or m.group(2) != "%08x" % crc:
            raise RuntimeError("put %s: the fox kept %s bytes crc %s, sent %d crc %08x" % (name, m.group(1), m.group(2), len(data), crc))

    def remove(self, name):
        try: self.cmd("rm " + name)
        except RuntimeError as e:
            if "no such file" not in str(e): raise

    def files(self):
        """{name: size} from `files`."""
        out = self.cmd("files")
        d = {}
        for tok in re.findall(r"(\S+) \((\d+) B\)|(\S+) (\d+)\b", out.split("\n")[0] if out else ""):
            n, sz = (tok[0], tok[1]) if tok[0] else (tok[2], tok[3])
            if n and n not in ("ok",): d[n] = int(sz)
        return d


def parse_banner(text):
    m = re.search(r"^FOX (.*)$", text, re.M)
    if not m: return None
    d = {"_raw": m.group(0)}
    for kv in re.findall(r'\S+=(?:"[^"]*"|\([^)]*\)|\S)*', m.group(1)):   # name="W1ABC FOX DE W1ABC" is one value
        k, _, v = kv.partition("="); d[k] = v[1:-1] if len(v) > 1 and v[0] == v[-1] == '"' else v
    return d


def pick_port(explicit):
    if explicit: return explicit
    ports = [p.device for p in serial.tools.list_ports.comports() if "Bluetooth" not in (p.description or "")]
    if len(ports) == 1: return ports[0]
    sys.exit("pass --port; candidates: %s" % ", ".join(ports) or "none")


def parse_args():
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0], formatter_class=argparse.RawDescriptionHelpFormatter, epilog=__doc__)
    ap.add_argument("--port")
    ap.add_argument("--board", default="seeed_xiao_esp32c3", help="target id: the defaults file to use (seeed_xiao_esp32c3 for the C3 + SA868; esp32c3, esp32c6, esp32c5, esp32s3, nrf52840 for the bare boards)")
    ap.add_argument("--channel", type=int, help="network foxes: the Wi-Fi channel for the access-point templates (net.channel) and the one channel wifi-probe uses (net.channels); 36 and up only on a dual-band target (the C5), and only a build newer than CircuitPython 10.3.2 starts a 5 GHz access point — on 10.3.2 the fox says so and falls back to channel 1, which --payload reports")
    ap.add_argument("--variant", help="network foxes: the physical board (hardware id, e.g. waveshare_esp32s3_nano) when the chip target has several; sets fox.json variant and its LED pin")
    ap.add_argument("--templates", default="all", help="comma list or all")
    ap.add_argument("--call", help="callmessage; default the placeholder N0CALL DECOY DECOY N0CALL, with which the fox stays silent (id=unset); with --fox, the file's id.callmessage")
    ap.add_argument("--fox", metavar="FILE", help="a fox.json to run instead of the template's bare defaults: the page's Deploy -> export (or a hand-written overlay) merged over the defaults, so every setting the page offers -- payload, stealth, sense, a PSK, a hidden SSID, deep sleep, a start time -- is tested on the bench with the same scan, portal and recording machinery. Its \"template\" picks the template when --templates is not given; the recording keeps the overlay, so a replay has it")
    ap.add_argument("--freq", type=float, help="frequency in MHz (default: the template default)")
    ap.add_argument("--module", help="radio module id from modules/ (e.g. sa868_dual); sets radio.family and ranges_mhz so --freq on the other band is allowed")
    ap.add_argument("--observe", type=float, default=8, help="seconds to watch each template run after its banner")
    ap.add_argument("--key-seconds", type=float, default=1, help="bench key test length; 0 skips keying")
    ap.add_argument("--yes-antenna", action="store_true", help="confirm an antenna or dummy load is connected")
    ap.add_argument("--no-restore", action="store_true", help="leave the last template on the board instead of restoring what was there")
    ap.add_argument("--report", help="JSON report path (default: hw_smoke-<uid>-<time>.json in the current directory)")
    ap.add_argument("--sniffer", help="port of a second board running tools/sniffer/code.py; verifies wifi-probe by what went over the air")
    ap.add_argument("--mpy", action="store_true", help="write foxlib precompiled (.mpy, firmware/mpy/<CircuitPython major>/, tools/build_mpy.py) instead of the sources; the sources on the board are removed as stale")
    ap.add_argument("--trace", action="store_true", help="network foxes: write settings.toml with FOX_TRACE = 1 so every init step is printed before the banner (a board that hangs on the way up shows where); removed again at the end unless --no-restore")
    ap.add_argument("--record", help="write every REPL exchange of this run to FILE (JSON) for firmware/sim/pty_board.py --replay")
    ap.add_argument("--payload", action="store_true", help="network foxes: scan with this computer's Wi-Fi (nmcli on Linux, netsh on Windows) while each Wi-Fi fox runs and require its name on the air (BSSID and signal go into the report); BLE is not checked from the host")
    ap.add_argument("--checkpoint", action="store_true", help="checkpoint foxes: join the fox's network with this computer's Wi-Fi (nmcli on Linux, netsh on Windows), ask its captive DNS, GET the sign-in page (the code must be on it), POST --find-call to /find, leave, then read finds.csv back over the REPL and require the row; the computer is off the internet while joined")
    ap.add_argument("--find-call", default="W1XYZ", help="the callsign --checkpoint hands in (a placeholder; it ends up in finds.csv on the board and in a recording)")
    ap.add_argument("--wifi", help="the computer's Wi-Fi interface for --payload/--checkpoint (default: the first one nmcli / netsh lists; on Windows the adapter's name, usually Wi-Fi)")
    ap.add_argument("--host-from", metavar="RECORDING", help="replay: take the host side of --payload/--checkpoint (scan, join, DNS, portal) from this recording's 'host' lines instead of the computer's Wi-Fi (tools/replay_check.py)")
    ap.add_argument("--portal-only", nargs="?", const=PORTAL_IP, metavar="HOST", help="no board: this computer is already on a checkpoint fox's network (joined by hand); run the DNS and portal checks against HOST (default %s) and exit. Needs neither nmcli nor netsh" % PORTAL_IP)
    ap.add_argument("-v", "--verbose", action="store_true")
    a = ap.parse_args()
    a.fox_overlay = None
    if a.fox:
        a.fox_overlay = json.load(open(a.fox))
        if not isinstance(a.fox_overlay, dict): sys.exit("--fox %s: not a JSON object" % a.fox)
        if a.templates == "all" and a.fox_overlay.get("template"): a.templates = a.fox_overlay["template"]
    a.call = a.call or ((a.fox_overlay or {}).get("id") or {}).get("callmessage") or PLACEHOLDER_CALL
    # a foxlib-c target (boards/<id>.json family foxlib-c): the console client, not the REPL one
    try:
        a.family = json.load(open(os.path.join(ROOT, "boards", a.board + ".json"))).get("family", "foxlib")
    except (OSError, ValueError):
        a.family = "foxlib"
    return a


def portal_only(a):
    """--portal-only: the DNS and portal checks against a fox this computer is already on. No board, no backend."""
    host = a.portal_only
    dns = dns_query("captive.apple.com", host)
    print("captive DNS at %s: %s" % (host, ("captive.apple.com -> %s" % dns) if dns else "no answer (captive_dns off, or this is not the fox's network)"))
    try:
        v = portal_visit(host, None, a.find_call)
    except OSError as e:
        sys.exit("portal at http://%s/: %s (is this computer on the fox's network?)" % (host, e))
    print("portal: GET %s, form %s, POST %s, logged %s" % (v["get"], "seen" if v["form_seen"] else "absent (ask_callsign off?)", v["post"], v["logged"]))
    print("the find is in finds.csv on the fox: Collect finds on the Bench tab, or hw_smoke --checkpoint with the board on serial reads it back")
    sys.exit(0 if v["get"] == 200 and (v["logged"] or not v["form_seen"]) else 1)


class Run:
    """One bench run, in phases. The REPL exchanges happen in exactly this order, and a recording replays them in it:

        identify -> make_writable -> save_before -> install_foxlib -> [for each template: deploy, boot, watch, bench]
        -> restore -> finish

    `a` is the command line, `r` the REPL, `report` what finish() writes; `before` is what was on the board."""

    def __init__(self, a):
        self.a = a
        self.idx = json.load(open(os.path.join(ROOT, "firmware/index.json")))
        self.templates = self.idx["templates"] if a.templates == "all" else a.templates.split(",")
        self.foxlib_version = open(os.path.join(ROOT, "firmware/foxlib/VERSION")).read().strip()
        self.recording = [] if a.record else None
        self.sniffer = None
        if a.sniffer:
            self.sniffer = Sniffer(a.sniffer)
            print("sniffer on %s: %s" % (a.sniffer, "hello %s" % self.sniffer.hello if self.sniffer.hello else "hello not seen in 8 s (probes are still counted; if the count stays 0, tools/sniffer/put.py puts code.py on this board)"))
        self.host = (ReplayHost(a.host_from) if a.host_from else HostWifi(a.wifi, self.recording)) if (a.payload or a.checkpoint) else None
        if self.host: print("host Wi-Fi: %s (%s)" % (self.host.iface, ", ".join(f for f, on in (("--payload", a.payload), ("--checkpoint", a.checkpoint)) if on)))
        self.r = self.open_link(pick_port(a.port))
        self.board_id = self.uid = self.cp_release = self.cp_version = ""
        self.report = None
        self.before = {}

    def open_link(self, port): return Repl(port, self.a.verbose, self.recording)

    # -- before the templates --------------------------------------------------------------------------------------

    def identify(self):
        """Who is on the port: board id, uid, CircuitPython; a warning when it is not the --board the defaults are for."""
        a, r = self.a, self.r
        print("interrupting whatever runs …")
        r.interrupt()
        ident = r.exec("import board, microcontroller, os, sys\nprint(board.board_id)\nprint(''.join('%02x' % b for b in microcontroller.cpu.uid))\nprint(os.uname().release)\nprint(os.uname().version)\n").strip().splitlines()
        self.board_id, self.uid, self.cp_release, self.cp_version = (ident + ["", "", "", ""])[:4]
        print("board %s  uid %s  CircuitPython %s" % (self.board_id, self.uid, self.cp_release))
        # the ids a target answers to: its hardware's and its variants' CircuitPython board ids (boards/<target>.json
        # names them; a chip target such as esp32s3 lists several physical boards), plus --variant's
        hw_ids = {a.board, a.variant}
        try:
            t = json.load(open(os.path.join(ROOT, "boards", a.board + ".json")))
            hw_ids.add(t.get("hardware")); hw_ids.update(t.get("variants") or [])
        except (OSError, ValueError):
            pass
        known = {a.board}
        for hw_id in hw_ids:
            if not hw_id: continue
            try:
                h = json.load(open(os.path.join(ROOT, "hardware", hw_id + ".json")))
            except (OSError, ValueError):
                continue
            cp = h.get("circuitpython") or {}
            known.add(cp.get("board_id")); known.update(cp.get("board_ids") or [])
        if self.board_id not in known:
            print("WARNING: board reports %s, deploying defaults for %s" % (self.board_id, a.board))
        self.report = {"generated": datetime.now().isoformat(timespec="seconds"), "board_id": self.board_id, "uid": self.uid, "circuitpython": self.cp_release, "cp_version": self.cp_version,
                       "foxlib": self.foxlib_version, "call": a.call, "freq": a.freq, "module": a.module, "sniffer": a.sniffer or "not used", "templates": {}}

    def make_writable(self):
        """A board with a CIRCUITPY drive (ESP32-S3, nRF52840): its files are the computer's, read-only to the board's
        code (which is what writes here), until firmware/boot.py gives them to the board. The remount works from the
        REPL only once the drive is ejected on the computer."""
        r = self.r
        fs = r.exec("try:\n import storage\n ro = storage.getmount('/').readonly\nexcept Exception:\n ro = False\n"
                    "if not ro:\n print('rw')\nelse:\n try:\n  storage.remount('/', False)\n  print('remounted')\n except Exception as e:\n  print('usb', e)\n").strip()
        if fs.startswith("usb"):
            sys.exit("\nThe board's files are read-only to the board: it shows up as a CIRCUITPY drive and the computer has it (%s).\n"
                     "Once per board, either:\n"
                     "  1. copy firmware/boot.py onto the CIRCUITPY drive, press the board's reset button, run this again; or\n"
                     "  2. eject the CIRCUITPY drive in the file manager (leave the cable in) and run this again.\n"
                     "After that the drive is read-only on the computer. To undo: import os; os.remove('boot.py') at the REPL, then reset." % fs[4:])
        if fs.startswith("remounted"):
            have = r.read_file("boot.py")
            if have is None or b"fox-bench boot.py" in have:
                r.write_file("boot.py", open(os.path.join(ROOT, "firmware/boot.py"), "rb").read())
                print("wrote boot.py: from the next reset the board's files belong to the board (the CIRCUITPY drive is read-only on the computer)")
            else:
                print("WARNING: the board has its own boot.py, left alone; without storage.remount('/', readonly=False) in it the next power-up is read-only again")

    def save_before(self):
        """What was on the board, to put back at the end."""
        self.before = {p: self.r.read_file(p) for p in ("code.py", "fox.json", "defaults.json")}
        print("saved current code.py/fox.json/defaults.json (%s)" % ", ".join(k for k, v in self.before.items() if v is not None))

    def install_foxlib(self):
        """foxlib once, verified: the files the templates of this run need (firmware/index.json's sets, from the import
        graph; tools/foxlib_deps.py), the rest of foxlib on the board removed as stale -- as the page's Deploy does.
        With --mpy the precompiled set for the board's CircuitPython major; with --trace a settings.toml."""
        a, r, idx = self.a, self.r, self.idx
        sets, tsets = idx.get("foxlib_sets") or {}, idx.get("template_sets") or {}
        wanted = {f for t in self.templates for f in sets.get(tsets.get(t, ""), idx["foxlib"])}
        need = [f for f in idx["foxlib"] if f in wanted]       # the index's order: VERSION last, as the page writes it (foxlib_deps.ordered)
        lib_dir = os.path.join(ROOT, "firmware/foxlib")
        mdir = None
        if a.mpy:
            # the precompiled set for the board's CircuitPython major (tools/build_mpy.py); VERSION stays a source file
            major = self.cp_release.split(".")[0]
            mdir = os.path.join(ROOT, "firmware/mpy", major)
            if not os.path.exists(os.path.join(mdir, "manifest.json")):
                raise SystemExit("--mpy: no precompiled set for CircuitPython %s.x (python3 tools/build_mpy.py)" % major)
            man = json.load(open(os.path.join(mdir, "manifest.json")))
            if man["foxlib"] != self.foxlib_version:
                raise SystemExit("--mpy: firmware/mpy/%s is foxlib %s, the repo has %s (rebuild it)" % (major, man["foxlib"], self.foxlib_version))
            need = [n[:-3] + ".mpy" if n.endswith(".py") else n for n in need]
        print("writing foxlib %s (%d of %d files: %s%s) …" % (self.foxlib_version, len(need), len(idx["foxlib"]), "+".join(sorted({tsets.get(t, "all") for t in self.templates})), ", precompiled .mpy" if a.mpy else ""), end="", flush=True)
        r.mkdir("foxlib")
        for name in need:
            src = os.path.join(mdir, "foxlib", name) if a.mpy and name.endswith(".mpy") else os.path.join(lib_dir, name)
            r.write_file("foxlib/" + name, open(src, "rb").read())
        for name in idx.get("root", []):           # safemode.py, beside code.py
            r.write_file(name, open(os.path.join(ROOT, "firmware", name), "rb").read())
            print(".", end="", flush=True)
        stale = [n for n in r.listdir("foxlib") if n not in need]
        for n in stale:
            r.exec("import os\nos.remove('foxlib/%s')" % n)
        print(" ok" + (" (removed stale: %s)" % ", ".join(stale) if stale else ""))
        if a.trace:
            have = r.read_file("settings.toml")
            if have and TRACE_MARK.encode() not in have:
                print("WARNING: the board has its own settings.toml, left alone; add  FOX_TRACE = 1  to it for the boot trace")
            else:
                r.write_file("settings.toml", TRACE_TOML.encode())
                print("wrote settings.toml: FOX_TRACE = 1 (the boot trace; removed at the end unless --no-restore)")

    # -- one template ----------------------------------------------------------------------------------------------

    def run_template(self, tid):
        """Deploy, boot, watch, bench. Everything the template does ends up in report["templates"][tid]; an exception
        anywhere makes it a FAIL with the message, and the next template still runs."""
        print("\n== %s" % tid)
        res = self.report["templates"][tid] = {}
        try:
            t = self.build_fox(tid, res)
            if t is None:
                return
            if not self.boot_template(t, res):
                return
            self.watch(t, res)
            if t["deep"]:
                res["bench"] = "skipped: deep sleep (the REPL is gone while the fox sleeps)"
                self.deep_last = True
                return
            self.deep_last = False
            self.bench(t, res)
        except Exception as e:
            res["ok"] = False; res["error"] = str(e); print("  ERROR:", e)

    def build_fox(self, tid, res):
        """The template's fox.json for this run: its defaults for --board with the callsign, --variant, --module and
        --freq applied. None when the template has no defaults for this board (skipped, ok: null)."""
        a = self.a
        tdir = os.path.join(ROOT, "firmware/templates", tid)
        manifest = json.load(open(os.path.join(tdir, "template.json")))
        dpath = os.path.join(tdir, "defaults", a.board + ".json")
        if not os.path.exists(dpath):
            res["ok"] = None; print("  no defaults for %s: not offered on this board, skipped" % a.board); return None
        try:
            tr = json.load(open(os.path.join(ROOT, "boards", a.board + ".json"))).get("radios")
        except (OSError, ValueError):
            tr = None
        if tr is not None and manifest.get("radios") and not set(manifest["radios"]) <= set(tr):
            # the target offers fewer radios than its chip has (the C3: BLE only, the core cannot run a Wi-Fi fox)
            res["ok"] = None; print("  needs %s, %s offers %s: not offered on this target, skipped" % ("+".join(manifest["radios"]), a.board, "+".join(tr))); return None
        defaults = json.load(open(dpath))
        net = manifest.get("contract") == "net"          # a network fox: no module, no plan, no payload
        fox = json.loads(json.dumps(defaults))
        ov = a.fox_overlay
        if ov is not None:
            if ov.get("template") and ov["template"] != tid:
                print("  --fox is for %s: this template runs its bare defaults" % ov["template"])
            else:
                if ov.get("board") and ov["board"] != a.board:
                    print("  NOTE: --fox was built for %s, deploying it on %s" % (ov["board"], a.board))
                skip = {"schema", "template", "board"}            # the run's own; everything else is the page's form
                fox = deep_merge(fox, {k: v for k, v in ov.items() if k not in skip})
                if ov.get("variant") and not a.variant: a.variant = ov["variant"]
                res["fox_file"] = os.path.basename(a.fox)
                on = [k for k in ("payload", "checkpoint", "stealth", "sense") if (fox.get(k) or {}).get("enabled")]
                sch = fox.get("schedule") or {}
                print("  fox.json from %s: net %s, schedule %s/%s%s" % (a.fox, (fox.get("net") or {}).get("kind", "?"), sch.get("kind"), sch.get("sleep"), (", features " + "+".join(on)) if on else ""))
        fox["id"]["callmessage"] = a.call
        if net:
            fox["id"]["use_callsign_as_name"] = True        # what a hunter's phone shows is the callsign
            if a.variant:
                vhw = json.load(open(os.path.join(ROOT, "hardware", a.variant + ".json")))
                nr = vhw.get("net") or vhw.get("roles") or {}
                fox["variant"] = a.variant
                fox["pins"] = {"led": nr.get("led"), "batt_sense": nr.get("batt_sense")}
        if a.module and not net:
            mod = json.load(open(os.path.join(ROOT, "modules", a.module + ".json")))
            fox["module"] = mod["id"]
            fox["radio"]["family"] = mod["family"]
            fox["radio"]["ranges_mhz"] = mod["ranges_mhz"]
        if a.freq and not net: fox["plan"]["frequencies_mhz"] = [a.freq]
        if a.channel and net and (fox.get("net") or {}).get("kind", "").startswith("wifi"):
            if fox["net"]["kind"] == "wifi-probe": fox["net"]["channels"] = [a.channel]
            else: fox["net"]["channel"] = a.channel
        fox.setdefault("fleet", {})["notes"] = "hw_smoke" + (" --fox " + os.path.basename(a.fox) if a.fox else "")
        res["template_version"] = manifest["version"]
        cp_cfg = fox.get("checkpoint") or {}
        portal = (cp_cfg.get("portal") or {}) if cp_cfg.get("enabled") else {}
        portal_on = bool(self.host and a.checkpoint and net and portal.get("enabled"))
        deep = bool(net and (fox.get("schedule") or {}).get("sleep") == "deep")
        if deep: print("  deep sleep: the console port is gone while the fox sleeps -- the host side runs, the REPL bench phase is skipped, and the restore waits for a wake")
        return {"tid": tid, "tdir": tdir, "manifest": manifest, "defaults": defaults, "fox": fox, "net": net, "portal": portal, "portal_on": portal_on,
                "finds_before": None, "banner": None, "deep": deep}

    def boot_template(self, t, res):
        """Write code.py / defaults.json / fox.json, reboot, wait for the banner. False when none came."""
        a, r, fox = self.a, self.r, t["fox"]
        r.interrupt()
        t["finds_before"] = r.read_file("finds.csv") if t["portal_on"] else None     # the board is left as it was found
        r.write_file("code.py", open(os.path.join(t["tdir"], "code.py"), "rb").read())
        r.write_file("defaults.json", json.dumps(t["defaults"]))
        r.write_file("fox.json", json.dumps(fox, indent=1))
        if not t["net"] and fox["payload"]["kind"] == "sstv":
            r.write_file(fox["payload"]["images_file"], b"")      # firmware falls back to its built-in test card
        t0 = time.monotonic()
        boot = r.reboot_and_capture()
        if "You are in safe mode" in boot:
            # the previous template's crash (a hard fault stays in safe mode until a reset): say why, reset, try once more
            res["safe_mode"] = safe_mode_reason(boot)
            print("  the board was in safe mode (%s) — resetting it and booting again" % res["safe_mode"])
            boot = r.hard_reset()
            if "You are in safe mode" in boot:
                res["ok"] = False; res["safe_mode_again"] = safe_mode_reason(boot); res["error"] = "safe mode: " + res["safe_mode_again"]
                print("  safe mode again after a reset (%s): this template's boot itself crashes the core" % res["safe_mode_again"]); return False
        res["boot_s"] = round(time.monotonic() - t0, 2)
        b = t["banner"] = parse_banner(boot)
        res["banner"] = b["_raw"] if b else None
        if b and b.get("mem"): res["mem_free"] = int(b["mem"]) if b["mem"].isdigit() else b["mem"]   # a network fox's heap after init
        res["boot_log"] = boot[-2000:]
        if a.trace:
            for l in boot.splitlines():
                if l.startswith("init: "): print("  " + l)
        if not b:
            res["ok"] = False; print("  no FOX banner within 20 s:\n" + "\n".join("    " + l for l in boot.strip().splitlines()[-8:])); return False
        print("  %s (%.1f s to banner)" % (b["_raw"], res["boot_s"]))
        return True

    def watch(self, t, res):
        """The fox runs: the sniffer counts a wifi-probe's probes, the host (--payload / --checkpoint) sees a Wi-Fi fox
        on the air and uses a checkpoint's portal, or the console is just listened to for --observe seconds. Then the
        verdict from the banner and from what was seen."""
        a, r, host, b, fox, net = self.a, self.r, self.host, t["banner"], t["fox"], t["net"]
        if self.sniffer and t["manifest"].get("contract") == "net" and (t["defaults"].get("net") or {}).get("kind") == "wifi-probe":
            # the probes carry the MAC and the SSID the banner names: count what went over the air while the fox runs
            mac = b.get("mac", ""); ssid = a.call   # hw_smoke deploys with use_callsign_as_name, so the SSID the fox probes for is the callsign
            seen = self.sniffer.watch(a.observe, mac, ssid)
            run = r.listen(0.1)
            res["sniffer"] = seen
            print("  sniffer: %d probe(s) from %s, %d with SSID %r, %d from others%s" % (seen["from_fox"], mac, seen["with_ssid"], ssid, seen["others"], " · " + json.dumps(seen["sample"][0]) if seen["sample"] else ""))
        elif host and net and (fox["net"].get("kind") or "").startswith("wifi") and fox["net"].get("kind") != "wifi-probe":
            self.watch_as_phone(t, res)
            run = "" if t["deep"] else r.listen(2)
        elif t["deep"]:
            run = ""
        else:
            run = r.listen(a.observe)
        res["observed"] = run.strip()[-1500:]
        if run.strip(): print("  while running: " + " | ".join(run.strip().splitlines()[-3:])[:200])
        if ROM_BOOT.search(run):
            # the chip's ROM bootloader talks only at a reset: the board went down while the fox ran (a hard fault in
            # the core, a brownout, the watchdog). What it says on the way back up is the next template's boot text.
            res["reset_during_run"] = True; res["ok"] = False
            print("  the board RESET during the run (bootloader output seen): a crash in CircuitPython's core, a brownout or the watchdog — the next boot's safe-mode line says which")
        res["ok"] = b.get("cfg") == "ok" and b.get("radio") == "ok" and (b.get("id") == "set" or a.call.startswith("N0CALL"))
        if res.get("sniffer") is not None and res["sniffer"]["with_ssid"] < 1:
            res["ok"] = False; print("  no probe request from the fox with its SSID reached the sniffer in %.1f s — nothing went over the air, or the sniffer is on the wrong channels" % a.observe)
        if b.get("cfg") != "ok": print("  cfg=%s — the firmware disagreed with the defaults or fox.json" % b.get("cfg"))
        if b.get("radio") == "skipped": print("  radio=skipped — not attempted because the config was fatal; nothing was transmitted")
        elif b.get("radio") != "ok": print("  radio=%s — module not answering (wiring, PD pin, baud)" % b.get("radio"))
        if res.get("on_air") is not None and not res["on_air"]["seen"]:
            res["ok"] = False

    def watch_as_phone(self, t, res):
        """The computer as a hunter's phone: is the fox's network on the air (--payload), and does its sign-in page
        work (--checkpoint: join, captive DNS, GET, POST, leave)."""
        a, host, b, fox, portal = self.a, self.host, t["banner"], t["fox"], t["portal"]
        name, mac, hidden = b.get("name", ""), b.get("mac", ""), bool(fox["net"].get("hidden"))
        if a.payload:
            seen = res["on_air"] = host.scan(max(a.observe, 20), ssid=None if hidden else name, bssid=mac if mac and mac != "?" else None)
            if seen["seen"]:
                print("  on the air: %r from %s, signal %s, channel %s (%d networks around, %d scan%s)%s" % (name, seen["bssid"], seen["signal"], seen["chan"], seen["networks"], seen["scans"], "" if seen["scans"] == 1 else "s",
                      "" if not mac or mac == "?" or seen["bssid"] == mac.upper() else " · NOTE: BSSID is not the %s fox.json asked for (bench-runbook Q12)" % mac.upper()))
                if a.channel and fox["net"].get("kind") != "wifi-probe" and str(seen["chan"]) not in ("", "None"):
                    res["channel_asked"] = a.channel
                    if str(seen["chan"]) == str(a.channel): print("  on channel %d as asked" % a.channel)
                    else: print("  NOTE: asked for channel %d, on the air on channel %s — the fox fell back (its boot log has the note) or the host adapter cannot hear that band" % (a.channel, seen["chan"]))
            else:
                print("  NOT on the air: %r not in %d scan(s) of %d network(s) in %.0f s — the fox never started its AP, or the host adapter is on another band" % (name, seen["scans"], seen["networks"], max(a.observe, 20)))
        if t["portal_on"]:
            pv = res["portal"] = {"joined": False}
            try:
                gw = host.join(name, psk=fox["net"].get("psk") or "")
                pv["joined"] = True; pv["host"] = gw
                pv["dns"] = host.dns(gw) if portal.get("captive_dns") else None
                pv.update(host.portal(gw, portal.get("code") or None, a.find_call))
            except (RuntimeError, OSError) as e:
                pv["error"] = str(e)[-160:]
            finally:
                host.leave()
            if pv.get("error"):
                print("  portal: %s%s" % ("joined %r, then " % name if pv["joined"] else "could not join %r: " % name, pv["error"]))
            else:
                print("  portal at http://%s/: GET %s, code %s, form %s, POST %s, %s · captive DNS %s" % (
                    pv["host"], pv["get"], "shown" if pv["code_seen"] else ("missing" if portal.get("code") else "none set"), "seen" if pv["form_seen"] else "absent",
                    pv["post"], ("logged %s" % a.find_call) if pv["logged"] else "not logged", ("captive.apple.com -> %s" % pv["dns"]) if pv["dns"] else ("no answer" if portal.get("captive_dns") else "off")))

    def bench(self, t, res):
        """The fox stopped, on a fresh VM: finds.csv read back after a checkpoint visit, then memory, import time, the
        radio's answers, and a short key (FM: key test; network: radio up) with the MAC on the air compared to fox.json."""
        a, r, fox, net = self.a, self.r, t["fox"], t["net"]
        r.interrupt()
        if t["portal_on"]:
            self.finds_readback(t, res)
        m = r.exec("import gc, time\ngc.collect()\na=gc.mem_free()\nt=time.monotonic()\nimport foxlib\nprint(a, gc.mem_free(), time.monotonic()-t)\n", timeout=60).split()
        res["mem_free_before"], res["mem_free_after_import"], res["import_s"] = int(m[0]), int(m[1]), round(float(m[2]), 2)
        if net:
            pre = "import gc\ntry:\n fox.deinit()\nexcept Exception:\n pass\nfrom foxlib.netfox import NetFox\nfox = NetFox('fox.json', defaults='defaults.json', quiet=True)\nif fox.fatal: raise RuntimeError('fox not usable: ' + fox.fatal)\ngc.collect()\n"
            out = r.exec(pre + "print(gc.mem_free())\nprint(fox.radio.status)\nprint(fox.rssi())\nprint(fox.radio.mac())\n", timeout=60).strip().splitlines()
            res["mem_free_with_fox"], res["probe"], res["rssi"], res["batt_v"] = int(out[0]), out[1], out[2], None
            print("  import %.1fs · free %d → %d → %d B · radio %s · scan %s · mac before up %s" % (res["import_s"], res["mem_free_before"], res["mem_free_after_import"], res["mem_free_with_fox"], out[1], out[2][:120], out[3]))
            if a.key_seconds > 0:
                res["key"] = r.exec(pre + "print(fox.key_for(%s))\n" % _num(a.key_seconds), timeout=60 + a.key_seconds).strip()
                print("  radio up %ss: %s" % (a.key_seconds, res["key"]))
                want = (fox.get("net") or {}).get("mac")
                got = re.search(r"\(([0-9A-Fa-f:?]+)\) for [0-9.]+ s(?:;|$)", res["key"])     # 1.11.3 appends "; note: …" when the radio did something differently
                if "; note: " in res["key"]: print("  radio notes: " + " · ".join(res["key"].split("; note: ")[1:]))
                if want and got:
                    res["mac_on_air"] = got.group(1).upper()
                    if fox["net"].get("kind") == "ble":          # a static random address: the two top bits set
                        want = "%02X%s" % (int(want[:2], 16) | 0xC0, want[2:])
                    if res["mac_on_air"] != want.upper():
                        print("  NOTE: the radio reports %s, fox.json asked for %s (bench-runbook Q12)" % (res["mac_on_air"], want.upper()))
        else:
            pre = "import foxlib, gc\ntry:\n fox.deinit()\nexcept Exception:\n pass\nfox = foxlib.Fox('fox.json', defaults='defaults.json', quiet=True)\nif fox.fatal: raise RuntimeError('fox not usable: ' + fox.fatal)\ngc.collect()\n"
            out = r.exec(pre + "print(gc.mem_free())\nprint(fox.radio.probe((146.5, 433.5)))\nprint(fox.radio.rssi())\nprint(fox.batt.read() if fox.batt else None)\n", timeout=60).strip().splitlines()
            res["mem_free_with_fox"], res["probe"], res["rssi"], res["batt_v"] = int(out[0]), out[1], out[2], out[3]
            print("  import %.1fs · free %d → %d → %d B · probe %s · rssi %s · batt %s" % (res["import_s"], res["mem_free_before"], res["mem_free_after_import"], res["mem_free_with_fox"], out[1], out[2], out[3]))
            if a.key_seconds > 0 and "keytest" in t["manifest"].get("capabilities", []):
                res["key"] = r.exec(pre + "print(fox.radio.key_for(%s))\n" % _num(a.key_seconds), timeout=60 + a.key_seconds).strip()
                print("  key test %ss: %s" % (a.key_seconds, res["key"]))

    def finds_readback(self, t, res):
        """After a --checkpoint visit: the row the fox logged, read back over the REPL; a finds.csv that was not there
        before is removed again. Sets the checkpoint verdict."""
        a, r, portal = self.a, self.r, t["portal"]
        pv = res["portal"]
        text = r.read_file("finds.csv") if pv["joined"] else None
        rows = finds_rows(text.decode(errors="replace"), a.find_call) if text else []
        pv["finds_rows"] = len(rows)
        if rows: pv["find"] = rows[-1]
        if t["finds_before"] is None and text is not None:
            r.exec("import os\nos.remove('finds.csv')")
        want_log = bool(portal.get("log"))
        pv["ok"] = bool(pv["joined"] and pv.get("get") == 200 and (pv.get("code_seen") or not portal.get("code")) and pv.get("logged")
                        and (pv["finds_rows"] >= 1 or not want_log) and (pv.get("dns") == pv.get("host") or not portal.get("captive_dns")))
        print("  finds.csv: %s%s" % (("%d row(s) for %s" % (len(rows), a.find_call)) + (" (+%s ms, cycle %s, via %s)" % (rows[-1].get("ms_since_boot"), rows[-1].get("cycle"), rows[-1].get("via")) if rows else "") if text else "not on the board",
                                     "" if t["finds_before"] is not None or text is None else " · removed again (it was not there before)"))
        if not pv["ok"]:
            res["ok"] = False
            why = ("not joined" if not pv["joined"] else "GET %s" % pv.get("get") if pv.get("get") != 200 else "code not on the page" if portal.get("code") and not pv.get("code_seen")
                   else "callsign not acknowledged" if not pv.get("logged") else "no finds.csv row" if want_log and pv["finds_rows"] < 1 else "captive DNS did not answer with the fox (bench-runbook Q5)")
            print("  checkpoint FAILED: %s" % why)

    # -- after the templates ---------------------------------------------------------------------------------------

    def restore(self):
        """Put back what was on the board (and take the trace settings.toml away), or leave the last template running."""
        a, r = self.a, self.r
        if getattr(self, "deep_last", False): r.wait_port(timeout=180)   # the last fox deep-sleeps: the port comes back at its next wake
        if not a.no_restore:
            r.interrupt()
            if a.trace:
                have = r.read_file("settings.toml")
                if have and TRACE_MARK.encode() in have: r.exec("import os\nos.remove('settings.toml')")
            for p, data in self.before.items():
                if data is not None: r.write_file(p, data)
                else: r.exec("import os\ntry:\n os.remove(%r)\nexcept OSError:\n pass\n" % p)
            boot = r.reboot_and_capture(timeout=10)
            b = parse_banner(boot)
            print("\nrestored what was on the board before%s" % (": " + b["_raw"] if b else ""))
        else:
            r.reboot_and_capture(timeout=10)
            print("\nleft %s running" % self.templates[-1])

    def finish(self):
        """The report file, the recording (scrubbed), the summary table; exit 1 if any template failed."""
        a, report = self.a, self.report
        path = a.report or "hw_smoke-%s-%s.json" % (self.uid[-6:], datetime.now().strftime("%Y%m%d-%H%M%S"))
        json.dump(report, open(path, "w"), indent=1)
        if a.record:
            args_rec = {k: (_num(v) if isinstance(v, (int, float)) and not isinstance(v, bool) else v) for k, v in vars(a).items() if k not in ("port", "record", "report")}
            args_rec.pop("fox_overlay", None)
            if a.fox_overlay is not None: args_rec["fox"] = a.fox_overlay      # the overlay itself, not a path: a replay writes it back to a file
            scrubbed = scrub_recording(self.recording, args_rec, a.call)
            rec = {"format": "fox-bench-bench-recording/2", "transport": "console" if isinstance(self.r, Console) else "repl", "generated": report["generated"], "board_id": self.board_id, "uid": self.uid,
                   "circuitpython": self.cp_release, "foxlib": self.foxlib_version, "args": args_rec, "exchanges": self.recording,
                   "_": "format 2: one 'write' line per file (path, size, crc) instead of its bytes; the callsign replaced by %s; scan results scrubbed (%s)" % (RECORD_CALL, scrubbed)}
            json.dump(rec, open(a.record, "w"), indent=0)
            print("recorded %d exchanges to %s (callsign -> %s; %s)" % (len(self.recording), a.record, RECORD_CALL, scrubbed))
            if any(x.get("ok") is False for x in report["templates"].values()):
                print("  (a template failed in this run: a recording replays its failure, so commit this file only from a run where every template passed)")
        print("\n%-14s %-5s %6s %7s %8s %6s %-8s" % ("template", "ok", "boot s", "import", "free B", "rssi", "key"))
        for tid, res in report["templates"].items():
            print("%-14s %-5s %6s %7s %8s %6s %-8s" % (tid, "skip" if res.get("ok") is None else "ok" if res.get("ok") else "FAIL", res.get("boot_s", ""), res.get("import_s", ""), res.get("mem_free_with_fox", ""), str(res.get("rssi", ""))[:6], res.get("key", res.get("error", "")[:30] if not res.get("ok") else "")))
        print("report: %s" % path)
        failed = [t for t, x in report["templates"].items() if x.get("ok") is False]
        if not failed:
            print("every template booted clean on %s — add %r to boards_tested in those template.json files if it is not there" % (self.board_id, self.board_id))
        sys.exit(1 if failed else 0)


class ConsoleRun(Run):
    """The same run on a foxlib-c board, over its serial console: no REPL, no code.py, nothing to install — the
    firmware is foxlib. defaults.json and fox.json go over with `put`, the fox reloads itself and prints its banner,
    the bench words are the console's own. build_fox, watch and watch_as_phone are the parent's (they do not touch
    the board)."""
    def __init__(self, a):
        Run.__init__(self, a)
        self.foxlib_version = "c-?"
        self.picofox = a.board.startswith("picofox")

    def open_link(self, port): return Console(port, self.a.verbose, self.recording, picofox=self.a.board.startswith("picofox"))

    def identify(self):
        a, r = self.a, self.r
        # `version`, with a few retries: for some seconds after a plug-in or a reset, a Linux desktop's ModemManager
        # holds a new port to probe it and the kernel echoes the fox's output back to it (the fox answers that noise
        # with err: lines, and may miss ours); the window passes on its own
        v = ""; echoed = False
        for attempt in range(5):
            try: v = r.cmd("version")
            except RuntimeError as e: v = str(e)
            except TimeoutError as e: v = ""; print("  no answer to `version` yet (%s)" % str(e)[:60])
            if re.search(r"^foxlib-c ", v, re.M): break
            if "unknown command" in v and re.search(r"unknown command '\S*(nitializing|FOX|ok|err)", v): echoed = True
            print("  the fox is busy with echoed lines, waiting..." if echoed else "  waiting for the fox...") if attempt < 4 else None
            r._drain(2.0)
        m = re.search(r"^foxlib-c (\S+)(?: board=(\S+))?", v, re.M)
        if not m:
            if echoed:
                sys.exit("the fox keeps reading its own output as commands: the computer is echoing the port back to it (on Linux a freshly plugged port has tty echo on and ModemManager opens it to probe it). Keep ModemManager off this port: docs/bench-runbook.md, \"ModemManager\"")
            sys.exit("not a foxlib-c console on %s: `version` answered %r (a CircuitPython board wants the REPL client: --board <its target>)" % (r.s.port, v.split("\n")[0]))
        self.foxlib_version = "c-" + m.group(1)
        self.board_id = m.group(2) or ("picofox-foxlibc" if self.picofox else "?")
        u = re.search(r"^uid=(\S+)", r.cmd("uid"), re.M)
        self.uid = u.group(1) if u else "?"
        self.cp_release = self.cp_version = "none (foxlib-c)"
        print("board %s  uid %s  foxlib-c %s" % (self.board_id, self.uid, m.group(1)))
        if self.board_id != a.board and not (self.picofox and self.board_id.startswith("picofox")):
            print("WARNING: the fox says it is %s, deploying defaults for %s" % (self.board_id, a.board))
        self.report = {"generated": datetime.now().isoformat(timespec="seconds"), "board_id": self.board_id, "uid": self.uid, "circuitpython": self.cp_release, "cp_version": self.cp_version,
                       "foxlib": self.foxlib_version, "call": a.call, "freq": a.freq, "module": a.module, "sniffer": a.sniffer or "not used", "templates": {}}

    def make_writable(self): pass

    def save_before(self):
        self.before = {p: self.r.read_file(p) for p in ("fox.json", "defaults.json")}
        print("saved current fox.json/defaults.json from the fox (%s)" % (", ".join(k for k, v in self.before.items() if v is not None) or "neither there"))

    def install_foxlib(self):
        print("foxlib-c %s is the firmware: nothing to install" % self.foxlib_version[2:])

    def boot_template(self, t, res):
        """put defaults.json then fox.json; the fox reloads about a second after the last and prints its banner."""
        a, r, fox = self.a, self.r, t["fox"]
        t["finds_before"] = r.read_file("finds.csv") if t["portal_on"] else None
        if not self.picofox:   # the ESP32 console takes the laptop's wall time (0.1.20); the banner reads it back as clock=
            try: r.cmd("clock " + time.strftime("%Y-%m-%dT%H:%M:%S"))
            except (RuntimeError, TimeoutError) as e: print("  clock not set: %s" % str(e)[:80])
        r.write_file("defaults.json", json.dumps(t["defaults"]))
        t0 = time.monotonic()
        r.write_file("fox.json", json.dumps(fox, indent=1))
        boot = r.wait_banner(timeout=20)
        res["boot_s"] = round(time.monotonic() - t0, 2)
        b = t["banner"] = parse_banner(boot)
        res["banner"] = b["_raw"] if b else None
        if b and b.get("mem"): res["mem_free"] = int(b["mem"]) if b["mem"].isdigit() else b["mem"]
        res["boot_log"] = boot[-2000:]
        if not b:
            res["ok"] = False; print("  no FOX banner within 20 s of the put:\n" + "\n".join("    " + l for l in boot.strip().splitlines()[-8:])); return False
        print("  %s (%.1f s to banner)" % (b["_raw"], res["boot_s"]))
        t["unbuilt"] = None
        for l in boot.splitlines():
            if "not in this firmware" in l or l.startswith("  cfg:"): print("  " + l.strip())
            m = re.search(r"note: (\S+) is not in this firmware yet", l)
            if m: t["unbuilt"] = m.group(1)
        return True

    def watch(self, t, res):
        """A kind the firmware has not built yet (the banner's note says so, and the target is experimental): the fox
        boots with the config, stays silent on purpose, and the template is a skip with that note — not a pass, not a
        failure. Everything else as the parent."""
        if t.get("unbuilt"):
            res["observed"] = self.r.listen(2).strip()[-500:]
            res["ok"] = None; res["skip"] = "%s is not in this firmware yet (the fox boots the config and stays silent)" % t["unbuilt"]
            cfgw = t["banner"].get("cfg", "")
            if cfgw != "ok" and "(not in this firmware)" not in res["boot_log"]: res["ok"] = False; print("  cfg=%s — the firmware disagreed with the defaults or fox.json" % cfgw)
            else: print("  skip: " + res["skip"])
            return
        Run.watch(self, t, res)
        if res["ok"] is False and t["banner"].get("cfg", "").startswith("partial(") and "(not in this firmware)" in res["boot_log"] and t["banner"].get("radio") == "ok":
            res["ok"] = True; print("  cfg=%s: a feature section the firmware has not built yet — accepted while the target is experimental" % t["banner"]["cfg"])

    def bench(self, t, res):
        """The console's bench words: the ESP32s answer `health` (JSON) and `scan`; the PicoFox `status` and `batt`; both
        `key <s>` (a carrier on the PicoFox, the radio up on a network fox), which ends with an ok line."""
        a, r, fox, net = self.a, self.r, t["fox"], t["net"]
        res["import_s"] = 0; res["mem_free_before"] = res["mem_free_after_import"] = res["mem_free_with_fox"] = res.get("mem_free")
        if net:
            try:
                h = json.loads(r.cmd("health", timeout=10).split("\n")[0])
                res["health"] = h; res["mem_free_with_fox"] = h.get("with_fox", h.get("free"))
            except (RuntimeError, ValueError) as e:
                res["health"] = str(e)
            try:
                sc = r.cmd("scan", timeout=30).split("\n"); res["rssi"] = " | ".join(l for l in sc if l and not l.startswith("ok"))[:200]; res["probe"] = "ok"
            except RuntimeError as e:
                res["rssi"] = str(e); res["probe"] = "scan failed"
            print("  health %s · scan %s" % (json.dumps(res["health"])[:100] if isinstance(res["health"], dict) else res["health"], str(res["rssi"])[:100]))
        else:
            st = r.cmd("status"); res["probe"] = next((l for l in st.split("\n") if l.startswith("revision=")), st.split("\n")[0])
            try: res["batt_v"] = r.cmd("batt").split("\n")[0]
            except RuntimeError: res["batt_v"] = None
            res["rssi"] = None
            print("  status %s · batt %s" % (res["probe"][:120], res["batt_v"]))
        if a.key_seconds > 0 and (net or "keytest" in t["manifest"].get("capabilities", [])) and not t.get("unbuilt"):
            out = r.cmd("key %s" % _num(a.key_seconds), timeout=a.key_seconds + 15).split("\n")
            res["key"] = next((l for l in out if l.startswith("ok ") or l.startswith("keyed")), out[-1])
            print("  key %ss: %s" % (a.key_seconds, res["key"]))
            if net:
                want = (fox.get("net") or {}).get("mac")
                got = re.search(r"\(([0-9A-Fa-f:?]+)\) for [0-9.]+ s", res["key"])
                if want and got:
                    res["mac_on_air"] = got.group(1).upper()
                    if fox["net"].get("kind") == "ble": want = "%02X%s" % (int(want[:2], 16) | 0xC0, want[2:])
                    if res["mac_on_air"] != want.upper(): print("  NOTE: the radio reports %s, fox.json asked for %s (bench-runbook Q12)" % (res["mac_on_air"], want.upper()))
        r.cmd("stop")

    def finds_readback(self, t, res):
        """finds.csv over `get`; removed with `rm` when it was not there before."""
        a, r, portal = self.a, self.r, t["portal"]
        pv = res["portal"]
        text = r.read_file("finds.csv") if pv["joined"] else None
        rows = finds_rows(text.decode(errors="replace"), a.find_call) if text else []
        pv["finds_rows"] = len(rows)
        if rows: pv["find"] = rows[-1]
        if t["finds_before"] is None and text is not None: r.remove("finds.csv")
        want_log = bool(portal.get("log"))
        pv["ok"] = bool(pv["joined"] and pv.get("get") == 200 and (pv.get("code_seen") or not portal.get("code")) and pv.get("logged")
                        and (pv["finds_rows"] >= 1 or not want_log) and (pv.get("dns") == pv.get("host") or not portal.get("captive_dns")))
        print("  finds.csv: %s" % (("%d row(s) for %s" % (len(rows), a.find_call)) if text else "not on the fox"))
        if not pv["ok"]: res["ok"] = False; print("  checkpoint FAILED")

    def restore(self):
        a, r = self.a, self.r
        if getattr(self, "deep_last", False): r.wait_port(timeout=180)
        if not a.no_restore:
            for p, data in self.before.items():
                if data is not None: r.write_file(p, data)
                else: r.remove(p)
            boot = r.wait_banner(timeout=10)
            b = parse_banner(boot)
            print("\nrestored what was on the fox before%s" % (": " + b["_raw"] if b else ""))
        else:
            print("\nleft %s running" % self.templates[-1])


def main():
    a = parse_args()
    if a.portal_only:
        portal_only(a)
    if not a.yes_antenna:
        sys.exit("Every template keys the transmitter within seconds of booting. Connect an antenna or dummy load, then pass --yes-antenna.")
    run = ConsoleRun(a) if a.family == "foxlib-c" else Run(a)
    run.identify()
    run.make_writable()
    run.save_before()
    run.install_foxlib()
    for tid in run.templates:
        run.run_template(tid)
    run.restore()
    run.finish()


if __name__ == "__main__":
    main()
