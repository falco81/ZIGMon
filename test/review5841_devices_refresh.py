#!/usr/bin/env python3
"""(5.84.1) Settings -> Devices keeps itself fresh: a gateway that comes online shows Online without F5.

Devices polls two things, the ESP32 gateways and the TVs, and rootTimer kept one timer a section - the TVs' replaced
the gateways', so the gateway tiles were drawn once and never again. The real dashboard (web/ through php -S, the real
daemon); the page's GET ?api=esp-admin answers one made-up gateway, Connecting... for the first 12 s and Online after.
test/review5841_devices_refresh.js counts the page's own asks for the gateways and the TVs and reads the tile.

    python3 test/review5841_devices_refresh.py < /dev/null

Ports 21610 (the API), 21611 (php -S). Every name is made up.
"""
import json
import os
import shutil
import socket
import subprocess
import sys
import tempfile
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent
W = Path(tempfile.mkdtemp(prefix='zigmon-devrefresh-'))
API_PORT, PHP_PORT = 21610, 21611
bad = []


def check(ok, what):
    if not ok:
        bad.append(what)
        print('  FAILED: ' + what)
    return ok


def sh(cmd, **kw):
    return subprocess.run(cmd, capture_output=True, text=True, **kw)


def port_free(port):
    for _ in range(30):
        s = socket.socket()
        try:
            s.bind(('127.0.0.1', port))
            s.close()
            return True
        except OSError:
            s.close()
            time.sleep(2)
    return False


node_path = sh(['npm', 'root', '-g']).stdout.strip()
if not node_path or not (Path(node_path) / 'playwright').exists():
    print('(left out: no playwright)')
    sys.exit(0)
for p in (API_PORT, PHP_PORT):
    if not port_free(p):
        print('port %d stays busy' % p)
        sys.exit(2)

sys.argv = ['zigmon']
sys.path.insert(0, str(HERE))
import zigmon                                               # noqa: E402

zigmon.log = lambda *a, **k: None
zigmon.load_config()
(W / 'state').mkdir()
zigmon.CONFIG.update({
    'db_file': str(W / 'z.db'), 'api_port': API_PORT, 'api_host': '127.0.0.1', 'token_file': str(W / 'token'),
    'pin': '', 'sensors': [], 'plugs': [], 'mqtt_host': '', 'log_file': '', 'state_dir': str(W / 'state'),
    'debug': 0, 'blacklist': 0, 'public_view': False, 'deck_dir': str(W / 'nodeck'), 'heating_enforce': 'never',
    'webproxy': 0})
d = zigmon.Daemon()
d.notify = lambda *a, **k: None
api = zigmon.ApiServer(d)
api.start()
time.sleep(0.3)
php = None
try:
    d.account_add('owner', 'admin', 'owner pass 12', must_change=False, quiet=True)
    web = W / 'web'
    shutil.copytree(str(HERE / 'web'), str(web))
    tx = (web / 'zigmon-api.php').read_text()
    tx = tx.replace("const ZIGMON_PORT  = 9849;", "const ZIGMON_PORT  = %d;" % API_PORT)
    tx = tx.replace("const ZIGMON_TOKEN = '/run/zigmon/api-token';", "const ZIGMON_TOKEN = '%s';" % (W / 'token'))
    check('%d;' % API_PORT in tx and str(W / 'token') in tx, 'zigmon-api.php was not pointed at the test daemon')
    (web / 'zigmon-api.php').write_text(tx)
    (W / 'token').write_text(d.token)
    php = subprocess.Popen(['php', '-S', '127.0.0.1:%d' % PHP_PORT, '-t', str(web)], cwd=str(web), stdout=subprocess.DEVNULL,
                           stderr=subprocess.DEVNULL, stdin=subprocess.DEVNULL, env=dict(os.environ, PHP_CLI_SERVER_WORKERS='4'))
    end = time.time() + 10
    while time.time() < end:
        try:
            socket.create_connection(('127.0.0.1', PHP_PORT), 0.2).close()
            break
        except OSError:
            time.sleep(0.1)
    shots = os.environ.get('SHOTS') or str(W / 'shots')
    print('Devices: a gateway Connecting... then Online, the page left alone')
    got = subprocess.run(['node', str(HERE / 'test' / 'review5841_devices_refresh.js')], capture_output=True, text=True, timeout=300,
                         cwd=str(W), stdin=subprocess.DEVNULL,
                         env=dict(os.environ, NODE_PATH=node_path, H_CFG=json.dumps({'base': 'http://127.0.0.1:%d' % PHP_PORT, 'shots': shots})))
    try:
        res = json.loads((got.stdout.strip().splitlines() or ['{}'])[-1])
    except ValueError:
        res = {'bad': ['the page script: ' + (got.stdout + got.stderr)[-1500:]]}
    for b_ in res.get('bad') or []:
        check(False, b_)
    check(res.get('checked', 0) >= 5, 'the page checked too little: %r' % res.get('checked'))
    for s_ in res.get('said') or []:
        print('  ' + s_)
    print('  %s checks' % res.get('checked'))
finally:
    if php:
        php.terminate()
        try:
            php.wait(10)
        except subprocess.TimeoutExpired:
            php.kill()
    try:
        api.stop()
    except Exception:                                       # noqa: BLE001
        pass

if bad:
    print('\n%d FAILED' % len(bad))
    sys.exit(1)
print('\nall good')
shutil.rmtree(str(W), ignore_errors=True)
