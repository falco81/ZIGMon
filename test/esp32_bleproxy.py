"""(5.78.0, gateway firmware 1.6.0) The Bluetooth proxy module against Home Assistant's own client.

The gateway speaks the ESPHome native API so Home Assistant adds it as an ESPHome device and uses its Bluetooth -
advertisements, and connections (GATT) to a device such as a Tuya lock whose keys only Home Assistant's Tuya BLE
login can fetch. This builds the protocol (esp32/ZigmonGateway/bleproxy_api.cpp) into a host program with a made-up
radio (esp32/tests/bleproxy_host.cpp) and drives it with aioesphomeapi - the library Home Assistant's ESPHome
integration uses - in a venv of its own: hello, device info with the proxy's features, raw advertisements, the free
connections, connect, the services with a characteristic's CCCD, read, a refused read, write answered by a
notification, a long write, disconnect, a connection that fails, and a password.

    python3 test/esp32_bleproxy.py < /dev/null

No network but loopback, and PyPI once for the venv. Every address and value is made up.
"""
import os
import re
import shutil
import subprocess
import sys
import tempfile
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent
TMP = Path(os.environ.get('TMPDIR') or tempfile.gettempdir())
VENV = TMP / 'zigmon-aioesphomeapi-venv'
bad = []


def check(ok, what):
    print(('ok   ' if ok else 'FAIL ') + what, flush=True)
    if not ok:
        bad.append(what)


print('static: the module, its registration, the mDNS service, the shared active scan')
src = (HERE / 'esp32/ZigmonGateway/mod_bleproxy.cpp').read_text()
ino = (HERE / 'esp32/ZigmonGateway/ZigmonGateway.ino').read_text()
check('gw::registry::add(gw::bleproxyModule());' in ino, 'registered')
check('bool enabledByDefault' not in src, 'off by default (the Module default)')
check('MDNS.addService("esphomelib", "tcp"' in src and 'addServiceTxt("esphomelib", "tcp", "mac"' in src,
      'announced as _esphomelib._tcp with its mac, for Home Assistant\'s discovery')
check('blescan::setActive(' in src and 'void setActive(bool on)' in (HERE / 'esp32/ZigmonGateway/core_blescan.cpp').read_text(),
      'the shared scanner asks for scan responses while the proxy wants them')
check(re.search(r'p\["key"\] = "port"', src) and 'pw["type"] = "password"' in src, 'its settings: port, connections, active scan, password')
check('password' not in re.sub(r'(pw|password|Password)[^\n]*', '', re.findall(r'LOG[IWE]\([^;]*;', src, re.S).__str__()),
      'no password in the log')

print('build the host program')
out = Path(tempfile.mkdtemp(prefix='zigmon-bleproxy-'))
exe = out / 'bleproxy_host'
r = subprocess.run(['g++', '-std=gnu++17', '-O1', '-Wall', '-Wextra', '-Werror', '-g',
                    str(HERE / 'esp32/tests/bleproxy_host.cpp'), str(HERE / 'esp32/ZigmonGateway/bleproxy_api.cpp'),
                    '-o', str(exe)], capture_output=True, text=True)
check(r.returncode == 0, 'built: %s' % r.stderr[-400:])

print('Home Assistant\'s client (aioesphomeapi) in a venv of its own')
py = VENV / 'bin' / 'python'
if not py.exists() or subprocess.run([str(py), '-c', 'import aioesphomeapi'], capture_output=True).returncode:
    subprocess.run([sys.executable, '-m', 'venv', str(VENV)], check=False)
    subprocess.run([str(VENV / 'bin' / 'pip'), 'install', '-q', 'aioesphomeapi==46.35.1'], check=False, timeout=600)
have = py.exists() and subprocess.run([str(py), '-c', 'import aioesphomeapi'], capture_output=True).returncode == 0
check(have, 'aioesphomeapi installed')

if have and exe.exists():
    for pw, port in (('', 16053), ('test-pw-1', 16054)):
        srv = subprocess.Popen([str(exe), str(port), pw], stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True)
        try:
            line = srv.stdout.readline()
            check(line.startswith('listening'), 'the host proxy listens: %r' % line)
            r = subprocess.run([str(py), str(HERE / 'esp32/tests/bleproxy_client.py'), str(port), pw],
                               capture_output=True, text=True, timeout=120)
            print(r.stdout.rstrip())
            check(r.returncode == 0 and 'ALL GOOD' in r.stdout,
                  'the client against the proxy%s: %s' % (' (password)' if pw else '', r.stderr[-600:] if r.returncode else ''))
        finally:
            srv.kill()
            srv.wait()
shutil.rmtree(out, ignore_errors=True)

print('all good' if not bad else '%d failed' % len(bad))
sys.exit(1 if bad else 0)
