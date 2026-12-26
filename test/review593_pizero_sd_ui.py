#!/usr/bin/env python3
"""(Pi) Settings -> Devices -> Raspberry Pi SD card (Playwright, desktop and phone): zigmon-gw.txt for a Raspberry Pi
Zero 2 W's first start, made in the browser.

  * the template the page carries (PI_TXT) is esp32/linux/pi/zigmon-gw.txt as it is;
  * the button next to Flash a new ESP / Set up over USB; the dialog: Download stays disabled until the SSID and a
    password of 8-63 characters are in; the time zone from the computer; the hostname turns valid as typed (lower case,
    spaces and _ to -, the rest dropped); the country upper case; SSH's fields only while it is on, a way in asked for (a
    key, or a password with password login), a private key refused, the red warning with root or password login; Show;
    nothing cut short or wider than a phone's window; no page error;
  * the file downloaded: Windows line ends, the first start reader (zigmon-gw-firstboot.py) takes every value typed and
    checks them good, the examples still notes;
  * nothing typed reaches ZIGMon: no password or the key in any request the page made.

    python3 test/review593_pizero_sd_ui.py < /dev/null           (H_SHOTS=/dir keeps the screenshots)

Ports 25935 (the API), 25936 (php -S). Every name, key and password is made up.
"""
import base64
import importlib.util
import json
import os
import re
import shutil
import socket
import struct
import subprocess
import sys
import tempfile
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent
W = Path(tempfile.mkdtemp(prefix='zigmon-pisd-'))
API_PORT, PHP_PORT = 25935, 25936
bad = []


def check(ok, what):
    if not ok:
        bad.append(what)
        print('  FAILED: ' + what)
    return ok


def until(fn, secs=10.0, step=0.05):
    end = time.time() + secs
    while time.time() < end:
        try:
            got = fn()
        except Exception:                                   # noqa: BLE001
            got = None
        if got:
            return got
        time.sleep(step)
    return None


TPL = (HERE / 'esp32' / 'linux' / 'pi' / 'zigmon-gw.txt').read_text(encoding='utf-8')
page_src = (HERE / 'web' / 'index.php').read_text(encoding='utf-8')
m = re.search(r'^var PI_TXT = (".*");$', page_src, re.M)
check(m and json.loads(m.group(1)) == TPL, 'PI_TXT is not esp32/linux/pi/zigmon-gw.txt')
spec = importlib.util.spec_from_file_location('fb', str(HERE / 'esp32' / 'linux' / 'pi' / 'zigmon-gw-firstboot.py'))
fb = importlib.util.module_from_spec(spec)
spec.loader.exec_module(fb)
KEY = 'ssh-ed25519 ' + base64.b64encode(struct.pack('>I', 11) + b'ssh-ed25519' + struct.pack('>I', 32) + b'\x22' * 32).decode() + ' me@pc'

sys.argv = ['zigmon']
sys.path.insert(0, str(HERE))
import zigmon                                               # noqa: E402

zigmon.log = lambda *a, **k: None
zigmon.load_config()
(W / 'state').mkdir()
zigmon.CONFIG.update({
    'db_file': str(W / 'z.db'), 'api_port': API_PORT, 'api_host': '127.0.0.1', 'token_file': str(W / 'token'),
    'pin': '', 'sensors': [], 'plugs': [], 'log_file': '', 'state_dir': str(W / 'state'), 'mqtt_host': '127.0.0.1',
    'mqtt_port': 1, 'debug': 0, 'blacklist': 0, 'public_view': False, 'heating_enforce': 'never'})
d = zigmon.Daemon()
d.notify = lambda *a, **k: None
api = zigmon.ApiServer(d)
api.start()
php = None
node_path = subprocess.run(['npm', 'root', '-g'], capture_output=True, text=True).stdout.strip()
shots = os.environ.get('H_SHOTS', '')
if shots:
    Path(shots).mkdir(parents=True, exist_ok=True)
try:
    d.account_add('owner', 'admin', 'owner pass 12', must_change=False, quiet=True)
    web = W / 'web'
    shutil.copytree(str(HERE / 'web'), str(web))
    t = (web / 'zigmon-api.php').read_text()
    t = t.replace("const ZIGMON_PORT  = 9849;", "const ZIGMON_PORT  = %d;" % API_PORT)
    t = t.replace("const ZIGMON_TOKEN = '/run/zigmon/api-token';", "const ZIGMON_TOKEN = '%s';" % (W / 'token'))
    (web / 'zigmon-api.php').write_text(t)
    (W / 'token').write_text(d.token)
    php = subprocess.Popen(['php', '-S', '127.0.0.1:%d' % PHP_PORT, '-t', str(web)], cwd=str(web),
                           stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, stdin=subprocess.DEVNULL,
                           env=dict(os.environ, PHP_CLI_SERVER_WORKERS='8'))
    until(lambda: socket.create_connection(('127.0.0.1', PHP_PORT), 0.2).close() or True, 10)
    if not node_path or not (Path(node_path) / 'playwright').exists():
        check(False, 'no playwright here')
        raise SystemExit
    (W / 'page.js').write_text((HERE / 'test' / 'review593_pizero_sd_ui.js').read_text())
    cfg = {'base': 'http://127.0.0.1:%d' % PHP_PORT, 'dir': str(W), 'key': KEY}
    got = subprocess.run(['node', str(W / 'page.js')], capture_output=True, text=True, timeout=600, cwd=str(W),
                         stdin=subprocess.DEVNULL, env=dict(os.environ, NODE_PATH=node_path, H_CFG=json.dumps(cfg), H_SHOTS=shots))
    try:
        res = json.loads((got.stdout.strip().splitlines() or ['{}'])[-1])
    except ValueError:
        res = {'bad': ['the page script: ' + (got.stdout + got.stderr)[-2500:]]}
    for x in res.get('bad') or []:
        check(False, x)
    check((res.get('checked') or 0) > 30, 'the page checked too little: %r' % res.get('checked'))
    sent = '\n'.join(res.get('sent') or [])
    for secret in ('correct horse 1', 'admin pass 12', KEY.split()[1]):
        check(secret not in sent, 'something typed went to ZIGMon: %s' % secret[:6])
    for f in res.get('files') or []:
        raw = Path(f).read_bytes()
        check(b'\r\n' in raw and b'\n' not in raw.replace(b'\r\n', b''), '%s: not Windows line ends' % f)
        vals, probs = fb.parse(fb.decode(raw))
        check(probs == [], '%s: the reader\'s problems: %r' % (f, probs))
        ok, probs = fb.check(vals, zone_exists=lambda z: z == 'Europe/Prague')
        check(probs == [], '%s: the checks: %r' % (f, probs))
        want = {'wifi_ssid': 'Home Net', 'wifi_password': 'correct horse 1', 'wifi_country': 'CZ', 'hostname': 'zigmon-obvk-1',
                'name': 'Obývák Pi', 'timezone': 'Europe/Prague', 'admin_password': 'admin pass 12', 'ssh': True,
                'ssh_user': 'admin', 'ssh_public_key': KEY, 'ssh_root_login': True}
        for k, v in want.items():
            check(ok.get(k) == v, '%s: %s = %r, not %r' % (f, k, ok.get(k), v))
        check('ssh_password_login' not in vals and 'root_password' not in vals, '%s: a setting not typed: %r' % (f, vals))
        check('# example: wifi_ssid = MyHomeWiFi' in raw.decode('utf-8'), '%s: the examples gone' % f)
    check(len(res.get('files') or []) == 2, 'the downloads: %r' % res.get('files'))
finally:
    if php:
        php.terminate()
shutil.rmtree(W, ignore_errors=True)
if bad:
    print('%d check(s) FAILED' % len(bad))
    sys.exit(1)
print('review593_pizero_sd_ui: all good')
