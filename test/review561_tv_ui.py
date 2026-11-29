#!/usr/bin/env python3
"""Apple TVs and LG TVs on the page, beside a Samsung, against the fakes (test/mockappletv.py,
test/mocklgtv.py, test/mocktv.py) and php -S (Playwright).

  * Add TV: the kind chosen first (Samsung, Apple TV, LG), then the search (mDNS for an Apple TV);
  * an Apple TV paired from the page: "Enter the PIN shown on the Apple TV", four boxes; a wrong
    PIN said as such, a new PIN shown, the right one: Paired;
  * the Apple TV's card: no mute, Play / Pause, Menu, Home, the app switcher; its remote: the
    Siri Remote's keys, no numbers or colours, the swipe area (a swipe is an arrow, a tap Select),
    no typing (said why); a press reaches the Apple TV;
  * the LG's card (its volume), its remote (inputs, numbers, colours), the inputs switched;
  * Settings - Devices - TVs: the brand on each, the Apple TV's keys "set" and two, the LG's
    client-key and its messages switch; none of the secrets anywhere on the page;
  * desktop and phone; with H_SHOTS=<dir>, the screenshots go there.

    python3 test/review561_tv_ui.py < /dev/null

Ports 20880 (the API), 20881 (php -S), 20882-20883 and 20884-20885 (two fake Apple TVs: Companion,
mDNS), 20886-20890 (the fake LG) and 20891-20893 (the fake Samsung).
"""
import json
import os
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
W = Path(tempfile.mkdtemp(prefix='zigmon-tvui561-'))
API_PORT, PHP_PORT = 20880, 20881
ATV1, ATV2 = (20882, 20883), (20884, 20885)
LG = (20886, 20887, 20888, 20889, 20890)
SAM = (20891, 20892, 20893)
bad = []


def check(ok, what):
    if not ok:
        bad.append(what)
        print('  FAILED: ' + what)
    return ok


def port_free(port, udp=False):
    for _ in range(60):
        s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM if udp else socket.SOCK_STREAM)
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


for p in (API_PORT, PHP_PORT, ATV1[0], ATV2[0], LG[0], LG[1], LG[4], SAM[0], SAM[1]):
    if not port_free(p):
        print('port %d stays busy' % p)
        sys.exit(2)
for p in (ATV1[1], ATV2[1], LG[2], LG[3], SAM[2]):
    if not port_free(p, udp=True):
        print('port %d (udp) stays busy' % p)
        sys.exit(2)

sys.argv = ['zigmon']
sys.path.insert(0, str(HERE))
import zigmon                                               # noqa: E402
import mockappletv                                          # noqa: E402
import mocklgtv                                             # noqa: E402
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
d.ATV_MDNS_TO = ('127.0.0.1', ATV1[1])
d.ATV_MDNS_PORT = ATV1[1]
d.LG_SSDP_TO = ('127.0.0.1', LG[3])
atv = mockappletv.FakeAppleTV(*ATV1).start()
atv2 = mockappletv.FakeAppleTV(*ATV2, name='Bedroom', model='AppleTV11,1').start()
atv2.pin = '2580'
lg = mocklgtv.FakeLgTV(*LG).start()
sam = mocktv.FakeTV(*SAM).start()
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
    # the Samsung, as 5.60 had it
    code, out = call('/api/tv', {'action': 'add', 'address': '127.0.0.1', 'name': 'Kitchen Samsung', 'ws_port': SAM[0],
                                 'http_port': SAM[1], 'wol_address': '127.0.0.1', 'wol_port': SAM[2]}, S)
    SID = out.get('id')
    call('/api/tv', {'action': 'pair', 'id': SID}, S)
    check(until(lambda: (d._tv_rt_of(SID).get('pair') or {}).get('state') == 'ok', 8), 'the Samsung paired')
    # the Apple TV, paired with its PIN
    code, out = call('/api/tv', {'action': 'add', 'brand': 'apple', 'address': '127.0.0.1', 'name': 'Living room Apple TV'}, S)
    check(code == 200, 'the Apple TV added: %s %r' % (code, out))
    AID = out.get('id')
    ADEV = 'tv:%s' % AID
    call('/api/tv', {'action': 'pair', 'id': AID}, S)
    check(until(lambda: (d._tv_rt_of(AID).get('pair') or {}).get('state') == 'pin', 5), 'the Apple TV shows a PIN')
    code, out = call('/api/tv', {'action': 'pair_pin', 'id': AID, 'pin': atv.pin}, S)
    check((out.get('pair') or {}).get('state') == 'ok', 'the Apple TV paired: %r' % out)
    check(until(lambda: len((d.tv_row(AID) or {}).get('apps') or []) == 9, 8), 'its apps')
    call('/api/tv', {'action': 'favourites', 'id': AID, 'favourites': ['com.netflix.Netflix', 'com.google.ios.youtube',
                                                                       'com.apple.TVMusic', 'com.disney.disneyplus']}, S)
    call('/api/tv/command', {'id': ADEV, 'action': 'app', 'value': 'Netflix'}, S)
    # the LG, paired by Allow, its messages allowed
    code, out = call('/api/tv', {'action': 'add', 'brand': 'lg', 'address': '127.0.0.1', 'name': 'Bedroom LG', 'port': LG[0],
                                 'plain_port': LG[1], 'wol_port': LG[2], 'wol_address': '127.0.0.1'}, S)
    LID = out.get('id')
    LDEV = 'tv:%s' % LID
    call('/api/tv', {'action': 'pair', 'id': LID}, S)
    check(until(lambda: (d._tv_rt_of(LID).get('pair') or {}).get('state') == 'ok', 8), 'the LG paired')
    check(until(lambda: len((d.tv_row(LID) or {}).get('inputs') or []) == 3, 8), 'the LG\'s inputs')
    call('/api/tv', {'action': 'toast_opt', 'id': LID, 'on': True}, S)
    check(until(lambda: d._tv_rt_of(LID).get('volume') == 12, 6), 'the LG\'s volume')
    secrets_ = [v for v in (d.tv_row(AID).get('creds') or {}).values()] + [d.tv_row(LID).get('token'), d.tv_row(SID).get('token')]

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
        (W / 'page.js').write_text((HERE / 'test' / 'review561_tv_ui.js').read_text())
        cfg = {'base': 'http://127.0.0.1:%d' % PHP_PORT, 'adev': ADEV, 'ldev': LDEV, 'pin2': atv2.pin, 'port2': ATV2[0],
               'secrets': [s for s in secrets_ if s]}
        shots = os.environ.get('H_SHOTS', '')
        got = subprocess.run(['node', str(W / 'page.js')], capture_output=True, text=True, timeout=900, cwd=str(W),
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
        check(res.get('checked', 0) > 30, 'the page checked too little: %r' % res.get('checked'))
        check((6, 2) in atv.hid and (14, 2) in atv.hid, 'the Apple TV card\'s presses: %r' % atv.hid[-8:])
        check((4, 2) in atv.hid, 'the swipe to the right did not reach the Apple TV: %r' % atv.hid[-8:])
        check(atv.hid.count((7, 2)) >= 2, 'the app switcher (Home twice): %r' % atv.hid[-8:])
        check('HDMI_2' in lg.inputs_set and 'UP' in lg.buttons, 'the LG\'s presses: %r %r' % (lg.inputs_set, lg.buttons[-4:]))
        two = next((r for r in d.tv_rows() if r.get('name') == 'Bedroom Apple TV'), None)
        check(two and two.get('paired_at') and atv2.wrong_pins == 1 and len(atv2.clients) == 1,
              'the second Apple TV paired from the page (a wrong PIN first): %r' % (two and {k: two.get(k) for k in ('host', 'port')}))
    for sv in secrets_:
        check(sv and not any(sv in line for line in LOG), 'a secret in the log')
finally:
    if php is not None:
        php.terminate()
    for x in (atv, atv2, lg, sam):
        try:
            x.stop()
        except Exception:                                  # noqa: BLE001
            pass

print('FAILED: %d' % len(bad) if bad else 'all good')
sys.exit(1 if bad else 0)
