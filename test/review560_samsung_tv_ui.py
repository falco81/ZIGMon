#!/usr/bin/env python3
"""Samsung TVs on the page, against two fake TVs (test/mocktv.py) and php -S (Playwright).

  * the TV's card on the Overview: its power in colour, the power button, the mini remote (the pad,
    the volume, back / home / source), the favourite apps; a press of it reaches the TV; an unpaired
    TV's card says so and has no remote;
  * the whole remote in a sheet: numbers, the colour keys, the media keys, the apps, typing;
  * Settings - Devices - TVs: the TVs with their token ("set" and its last two), certificate, Wake-on-
    LAN and apps; a favourite taken off and put back; pairing shows "Allow on the TV now…" and waits
    until the TV allows; adding searches the network;
  * the Stream Deck permissions have a TVs card; the editors offer the TV and its actions;
  * the token nowhere on the page.

    python3 test/review560_samsung_tv_ui.py < /dev/null        (H_SHOTS=<dir> keeps the screenshots)

Ports 20430 (the API), 20431-20433 and 20434-20436 (the fake TVs) and 20437 (php -S).
"""
import json
import os
import shutil
import socket
import subprocess
import sys
import tempfile
import threading
import time
import urllib.error
import urllib.request
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(HERE / 'test'))
W = Path(tempfile.mkdtemp(prefix='zigmon-tvui-'))
API_PORT, PHP_PORT = 20430, 20437
TV1, TV2 = (20431, 20432, 20433), (20434, 20435, 20436)
bad = []


def check(ok, what):
    if not ok:
        bad.append(what)
        print('  FAILED: ' + what)
    return ok


def port_free(port):
    for _ in range(60):
        s = socket.socket()
        try:
            s.bind(('127.0.0.1', port))
            s.close()
            return True
        except OSError:
            s.close()
            time.sleep(2)
    return False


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


for p in (API_PORT, PHP_PORT) + TV1 + TV2:
    if not port_free(p):
        print('port %d stays busy' % p)
        sys.exit(2)

sys.argv = ['zigmon']
sys.path.insert(0, str(HERE))
import zigmon                                               # noqa: E402
import mocktv                                               # noqa: E402

LOG = []
zigmon.log = lambda msg, level='info', *a, **k: LOG.append('%s %s' % (level, msg))
zigmon.load_config()
(W / 'state').mkdir()
zigmon.CONFIG.update({
    'db_file': str(W / 'z.db'), 'api_port': API_PORT, 'api_host': '127.0.0.1', 'token_file': str(W / 'token'),
    'pin': '', 'sensors': [], 'plugs': [], 'mqtt_host': '', 'log_file': '', 'state_dir': str(W / 'state'),
    'debug': 0, 'blacklist': 0, 'public_view': False, 'deck_dir': str(W / 'nodeck'), 'heating_enforce': 'never'})

d = zigmon.Daemon()
d.notify = lambda *a, **k: None
d.TV_POLL_S = 1.0
d.TV_PAIR_WAIT_S = 30.0
tv = mocktv.FakeTV(*TV1).start()
tv2 = mocktv.FakeTV(*TV2, mac='5c:49:7d:11:22:33', name='[TV] Samsung The Frame (43)', model='QE43LS03BAUXXH').start()
api = zigmon.ApiServer(d)
api.start()
time.sleep(0.3)


def call(path, body=None, session=None):
    headers = {'X-Zigmon-Token': d.token, 'Content-Type': 'application/json', 'X-Zigmon-Client': '192.168.40.10'}
    if session:
        headers['X-Zigmon-Session'] = session
    req = urllib.request.Request('http://127.0.0.1:%d%s' % (API_PORT, path), headers=headers,
                                 data=None if body is None else json.dumps(body).encode(),
                                 method='GET' if body is None else 'POST')
    try:
        with urllib.request.urlopen(req, timeout=40) as r:
            return r.status, json.loads(r.read() or b'{}')
    except urllib.error.HTTPError as e:
        return e.code, json.loads(e.read() or b'{}')


php = None
try:
    d.account_add('owner', 'admin', 'owner pass 12', must_change=False, quiet=True)
    S = call('/api/auth/login', {'name': 'owner', 'password': 'owner pass 12'})[1].get('token') or ''
    code, out = call('/api/tv', {'action': 'add', 'address': '127.0.0.1', 'name': 'Living room TV', 'ws_port': TV1[0],
                                 'http_port': TV1[1], 'wol_address': '127.0.0.1', 'wol_port': TV1[2]}, S)
    check(code == 200, 'add: %s %r' % (code, out))
    TVID = out.get('id')
    DEV = 'tv:%s' % TVID
    call('/api/tv', {'action': 'pair', 'id': TVID}, S)
    check(until(lambda: (d._tv_rt_of(TVID).get('pair') or {}).get('state') == 'ok', 8), 'pairing')
    check(until(lambda: len((d.tv_row(TVID) or {}).get('apps') or []) == 8, 8), 'the apps')
    call('/api/tv', {'action': 'favourites', 'id': TVID, 'favourites': ['3201907018807', '111299001912', '3201606009684']}, S)
    tv.front = '3201907018807'
    tv2.prompt = 'ignore'
    code, out = call('/api/tv', {'action': 'add', 'address': 'localhost', 'name': 'Bedroom TV', 'ws_port': TV2[0],
                                 'http_port': TV2[1], 'wol_address': '127.0.0.1', 'wol_port': TV2[2]}, S)
    check(code == 200, 'the second: %s %r' % (code, out))
    TV2ID = out.get('id')
    check(until(lambda: d._tv_rt_of(TVID).get('app') == 'Netflix', 6), 'the app in front')
    TOKEN = (d.tv_row(TVID) or {}).get('token') or ''

    def allow_later():
        # the person choosing Allow on the bedroom TV, a while after the page asked
        if until(lambda: tv2.asked > 0, 120, 0.2):
            time.sleep(4.0)
            tv2.prompt = 'allow'
            for c in list(tv2.clients):
                threading.Thread(target=tv2._admit, args=(c,), daemon=True).start()
    threading.Thread(target=allow_later, daemon=True).start()

    print('the page')
    web = W / 'web'
    shutil.copytree(str(HERE / 'web'), str(web))
    t = (web / 'zigmon-api.php').read_text()
    t = t.replace("const ZIGMON_PORT  = 9849;", "const ZIGMON_PORT  = %d;" % API_PORT)
    t = t.replace("const ZIGMON_TOKEN = '/run/zigmon/api-token';", "const ZIGMON_TOKEN = '%s';" % (W / 'token'))
    (web / 'zigmon-api.php').write_text(t)
    (W / 'token').write_text(d.token)
    php = subprocess.Popen(['php', '-S', '127.0.0.1:%d' % PHP_PORT, '-t', str(web)], cwd=str(web),
                           stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, stdin=subprocess.DEVNULL,
                           env=dict(os.environ, PHP_CLI_SERVER_WORKERS='6'))
    until(lambda: socket.create_connection(('127.0.0.1', PHP_PORT), 0.2).close() or True, 10)
    node_path = subprocess.run(['npm', 'root', '-g'], capture_output=True, text=True).stdout.strip()
    if not node_path or not (Path(node_path) / 'playwright').exists():
        check(False, 'no playwright here')
    else:
        (W / 'page.js').write_text((HERE / 'test' / 'review560_samsung_tv_ui.js').read_text())
        cfg = {'base': 'http://127.0.0.1:%d' % PHP_PORT, 'dev': DEV, 'token': TOKEN}
        shots = os.environ.get('H_SHOTS', '')
        got = subprocess.run(['node', str(W / 'page.js')], capture_output=True, text=True, timeout=600, cwd=str(W),
                             stdin=subprocess.DEVNULL,
                             env=dict(os.environ, NODE_PATH=node_path, H_CFG=json.dumps(cfg), H_SHOTS=shots))
        try:
            res = json.loads((got.stdout.strip().splitlines() or ['{}'])[-1])
        except ValueError:
            res = {'bad': ['the page script: ' + (got.stdout + got.stderr)[-1500:]]}
        for b in res.get('bad') or []:
            check(False, 'page: ' + b)
        for line in res.get('said') or []:
            print('  ' + line)
        check(res.get('checked', 0) > 25, 'the page checked too little: %r' % res.get('checked'))
        check('KEY_VOLUP' in tv.keys and 'KEY_ENTER' in tv.keys, 'the card\'s presses did not reach the TV: %r' % tv.keys)
        check('KEY_5' in tv.keys and 'KEY_RED' in tv.keys and 'Kolja' in tv.texts, 'the remote\'s presses: %r %r' % (tv.keys, tv.texts))
        check((d.tv_row(TV2ID) or {}).get('paired_at'), 'the bedroom TV not paired from the page')
    check(TOKEN and not any(TOKEN in line for line in LOG), 'the token in the log')
finally:
    if php is not None:
        php.terminate()
    for x in (tv, tv2):
        try:
            x.stop()
        except Exception:                                  # noqa: BLE001
            pass

print('FAILED: %d' % len(bad) if bad else 'all good')
sys.exit(1 if bad else 0)
