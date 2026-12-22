#!/usr/bin/env python3
"""Put tools/sniffer/code.py on a CircuitPython board and wait for its hello line.

    python3 tools/sniffer/put.py /dev/ttyACM1        (Linux)
    python tools\\sniffer\\put.py COM25                (Windows)

The board needs CircuitPython with wifi.Monitor (10.3 or later on the XIAO ESP32s); the page's Board tab flashes it.
Run from the repository root. The fox's own code.py goes back with the page's Deploy or hw_smoke.py.
"""
import os, sys
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", ".."))
from tools.hw_smoke import Repl   # noqa: E402

def main():
    if len(sys.argv) != 2:
        print(__doc__); return 2
    here = os.path.dirname(os.path.abspath(__file__))
    r = Repl(sys.argv[1]); r.interrupt()
    r.write_file("code.py", open(os.path.join(here, "code.py"), "rb").read())
    out = r.reboot_and_capture(until=rb'"role": ?"sniffer"')
    text = out.decode(errors="replace") if isinstance(out, bytes) else str(out)
    if '"role":' in text or '"role": ' in text:
        print("sniffer running on %s" % sys.argv[1]); return 0
    print(text); print("no hello line: the board's CircuitPython may lack wifi.Monitor (reflash 10.3 or later from the Board tab)"); return 1

if __name__ == "__main__":
    sys.exit(main())
