import sys
from tools.hw_smoke import Repl
r = Repl(sys.argv[1])
r.interrupt()
r.write_file('code.py', open('tools/sniffer/code.py', 'rb').read())
print(r.reboot_and_capture(until=b'role'))