#!/usr/bin/env python3
"""(5.93.2) Every box on the dashboard in the app's own style. The deck's page name ("Page 1") and the tile picker's
"Find an item" on a Raspberry Pi's sheet were the browser's bare grey bevelled boxes in a small font. Checks, against a
fake Pi and a fake ESP32-S3 (test/mockesp.py): every tab, every Settings section, every section of both gateways'
sheets and the deck's tile picker - each text, number and list box that shows has the app's border, corners, font size
and background (test/review5932_input_styles.js); the tile picker filters with the shared query search; a Pi's deck names
the Pirate Audio HAT's screen, not the Core2's. Plus a static check: no box in web/index.php made bare.

    TMPDIR=/tmp/claude-0/esptmp python3 test/review5932_input_styles.py < /dev/null

Fails before 5.93.2. Ports 25940 (the API), 25941 / 25942 (the fake gateways), 25946 (php). Names made up.
"""
import json
import os
import re
import shutil
import socket
import subprocess
import sys
import tempfile
import time
import urllib.error
import urllib.request
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(HERE / 'test'))
W = Path(tempfile.mkdtemp(prefix='zigmon-inputs-'))
API_PORT, GW1_PORT, GW2_PORT, PHP_PORT = 25940, 25941, 25942, 25946
GW1, GW2 = 'c0c0c0c0c0e1', 'c0c0c0c0c0e2'
bad = []


def check(ok, what):
    print(('ok    ' if ok else 'FAIL  ') + what)
    if not ok:
        bad.append(what)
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


# -- static: the floor under every box (zero weight, so a component's own rule still decides), and the deck's words --------
page = (HERE / 'web' / 'index.php').read_text()
floor = re.search(r':where\(input:not\([^)]*\),textarea\)\{([^}]*)\}', page)
check(floor is not None and all(w in floor.group(1) for w in ('border:1px solid', 'border-radius', 'background-color', 'font-size')),
      'the page has a floor style for every box: %r' % (floor and floor.group(1)))
deck = page[page.index('function espShDeck('):page.index('function espDeckItem(')]
check('Pirate Audio' in deck, 'the deck names the Pi\'s own screen')

sys.argv = ['zigmon']
sys.path.insert(0, str(HERE))
import zigmon                                               # noqa: E402
import mockesp                                              # noqa: E402

LOG = []
zigmon.log = lambda msg, level='info', *a, **k: LOG.append('%s %s' % (level, msg))
zigmon.load_config()
(W / 'state').mkdir()
zigmon.CONFIG.update({
    'db_file': str(W / 'z.db'), 'api_port': API_PORT, 'api_host': '127.0.0.1', 'token_file': str(W / 'token'),
    'pin': '', 'sensors': [], 'plugs': [], 'log_file': '', 'state_dir': str(W / 'state'), 'mqtt_host': '127.0.0.1',
    'mqtt_port': 1, 'debug': 0, 'blacklist': 0, 'public_view': False, 'deck_dir': str(W / 'nodeck'),
    'heating_enforce': 'never'})

d = zigmon.Daemon()
d.notify = lambda *a, **k: None
api = zigmon.ApiServer(d)
api.start()
time.sleep(0.3)
pi = mockesp.FakeGateway(GW1_PORT, name='Desk Pi', gw_id=GW1, fw='1.15.0', model='linux', board='rpi-zero2w').start()
s3 = mockesp.FakeGateway(GW2_PORT, name='Plain S3', gw_id=GW2, fw='1.15.0').start()


def call(path, body=None, session=None):
    h = {'X-Zigmon-Token': d.token, 'Content-Type': 'application/json', 'X-Zigmon-Client': '192.168.40.10'}
    if session:
        h['X-Zigmon-Session'] = session
    req = urllib.request.Request('http://127.0.0.1:%d%s' % (API_PORT, path), headers=h,
                                 data=None if body is None else json.dumps(body).encode(),
                                 method='GET' if body is None else 'POST')
    try:
        with urllib.request.urlopen(req, timeout=60) as r:
            return r.status, json.loads(r.read() or b'{}')
    except urllib.error.HTTPError as e:
        try:
            return e.code, json.loads(e.read() or b'{}')
        except ValueError:
            return e.code, {}


try:
    PASSWORD = 'owner pass 12'
    d.account_add('owner', 'admin', PASSWORD, must_change=False, quiet=True)
    S = call('/api/auth/login', {'name': 'owner', 'password': PASSWORD})[1].get('token') or ''
    check(bool(S), 'signed in')
    for gw, port, name in ((pi, GW1_PORT, 'Desk Pi'), (s3, GW2_PORT, 'Plain S3')):
        code, out = call('/api/esp', {'action': 'pair', 'address': '127.0.0.1:%d' % port, 'code': gw.new_code(),
                                      'fingerprint': gw.fingerprint, 'confirmed': True, 'name': name}, S)
        check(code == 200, 'pairing %s: %s' % (name, code))
        call('/api/esp', {'action': 'detect', 'id': gw.gw_id}, S)
    check(until(lambda: d._esp_rt_of(GW1).get('online') and d._esp_rt_of(GW2).get('online'), 15), 'both online')

    node_path = subprocess.run(['npm', 'root', '-g'], capture_output=True, text=True).stdout.strip()
    if not node_path or not (Path(node_path) / 'playwright').exists() or not shutil.which('php'):
        print('(the page left out: no playwright or php)')
    else:
        web = W / 'web'
        shutil.copytree(str(HERE / 'web'), str(web))
        tx = (web / 'zigmon-api.php').read_text()
        tx = tx.replace("const ZIGMON_PORT  = 9849;", "const ZIGMON_PORT  = %d;" % API_PORT)
        tx = tx.replace("const ZIGMON_TOKEN = '/run/zigmon/api-token';", "const ZIGMON_TOKEN = '%s';" % (W / 'token'))
        (web / 'zigmon-api.php').write_text(tx)
        (W / 'token').write_text(d.token)
        php = subprocess.Popen(['php', '-S', '127.0.0.1:%d' % PHP_PORT, '-t', str(web)], cwd=str(web), stdout=subprocess.DEVNULL,
                               stderr=subprocess.DEVNULL, stdin=subprocess.DEVNULL, env=dict(os.environ, PHP_CLI_SERVER_WORKERS='6'))
        try:
            until(lambda: socket.create_connection(('127.0.0.1', PHP_PORT), 0.2).close() or True, 10)
            got = subprocess.run(['node', str(HERE / 'test' / 'review5932_input_styles.js')], capture_output=True, text=True,
                                 timeout=1200, cwd=str(W), stdin=subprocess.DEVNULL,
                                 env=dict(os.environ, NODE_PATH=node_path, H_CFG=json.dumps({
                                     'base': 'http://127.0.0.1:%d' % PHP_PORT, 'shots': os.environ.get('SHOTS') or '',
                                     'gws': [GW1, GW2], 'pi': GW1, 'password': PASSWORD})))
            try:
                res = json.loads((got.stdout.strip().splitlines() or ['{}'])[-1])
            except ValueError:
                res = {'bad': ['the page script: ' + (got.stdout + got.stderr)[-1500:]]}
            for b_ in res.get('bad') or []:
                check(False, 'page: ' + b_)
            check(res.get('checked', 0) >= 40, 'the page checked too little: %r' % res.get('checked'))
            print('  %d views, %d boxes looked at' % (res.get('checked', 0), res.get('seen', 0)))
        finally:
            php.terminate()
finally:
    for g in (pi, s3):
        try:
            g.stop()
        except Exception:                                   # noqa: BLE001
            pass
    shutil.rmtree(W, ignore_errors=True)

print()
if bad:
    print('%d failed' % len(bad))
    sys.exit(1)
print('all good')
