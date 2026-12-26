#!/usr/bin/env python3
"""(5.90.2) A gateway without PSRAM - the ESP32-WROOM-32 - fits one TLS session (~36 KB of its internal RAM) and no
second: ZIGMon's long poll held one, so its own web page and Detect were refused ("Connection reset by peer"). Against
two fake gateways (test/mockesp.py), a WROOM-32 and an ESP32-S3:

  * the WROOM-32's events are asked with wait=0, every ESP_LEAN_POLL_S - never a long poll held;
  * ZIGMon's calls to it go one at a time, also when several are made at once (Detect three times together);
  * the ESP32-S3 keeps its long poll (wait=25), and calls to it may run side by side.

    TMPDIR=/tmp/claude-0/esptmp python3 test/review5902_esp_lean.py < /dev/null

Fails before 5.90.2 (a long poll held on the WROOM-32, calls side by side). Ports 25910-25912. Every name is made up.
"""
import json
import sys
import tempfile
import threading
import time
import urllib.request
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(HERE / 'test'))
W = Path(tempfile.mkdtemp(prefix='zigmon-lean-'))
API_PORT, GW1_PORT, GW2_PORT = 25910, 25911, 25912
GW1, GW2 = 'a1b2c3d4e6f1', 'a1b2c3d4e6f2'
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


sys.argv = ['zigmon']
sys.path.insert(0, str(HERE))
import zigmon                                               # noqa: E402
import mockesp                                              # noqa: E402

zigmon.log = lambda msg, level='info', *a, **k: None
zigmon.load_config()
(W / 'state').mkdir()
zigmon.CONFIG.update({
    'db_file': str(W / 'z.db'), 'api_port': API_PORT, 'api_host': '127.0.0.1', 'token_file': str(W / 'token'),
    'pin': '', 'sensors': [], 'plugs': [], 'log_file': '', 'state_dir': str(W / 'state'), 'mqtt_host': '127.0.0.1',
    'mqtt_port': 1, 'debug': 0, 'blacklist': 0, 'public_view': False, 'deck_dir': str(W / 'nodeck'),
    'heating_enforce': 'never'})

LEAN_S = getattr(zigmon.Daemon, 'ESP_LEAN_POLL_S', 3.0)   # before 5.90.2: none
d = zigmon.Daemon()
d.notify = lambda *a, **k: None
api = zigmon.ApiServer(d)
api.start()
time.sleep(0.3)
wroom = mockesp.FakeGateway(GW1_PORT, name='Shed gateway', gw_id=GW1, fw='1.12.1', model='esp32', board='esp32-wroom32',
                            led=False).start()
s3 = mockesp.FakeGateway(GW2_PORT, name='Porch gateway', gw_id=GW2, fw='1.12.1').start()

# every request each fake gateway answers: (start, end, method, path), and the most it ever had at once
REC = {GW1: [], GW2: []}
ASKED = {GW1: [], GW2: []}          # each request as it comes (a long poll is answered only later)
LIVE = {GW1: [0, 0], GW2: [0, 0]}
LK = threading.Lock()


def watch(gw):
    orig = gw.handle

    def handle(req, method):
        with LK:
            LIVE[gw.gw_id][0] += 1
            LIVE[gw.gw_id][1] = max(LIVE[gw.gw_id][1], LIVE[gw.gw_id][0])
        t0 = time.time()
        with LK:
            ASKED[gw.gw_id].append(req.path)
        try:
            return orig(req, method)
        finally:
            with LK:
                LIVE[gw.gw_id][0] -= 1
                REC[gw.gw_id].append((t0, time.time(), method, req.path))
    gw.handle = handle


watch(wroom)
watch(s3)


def call(path, body=None, session=None):
    h = {'X-Zigmon-Token': d.token, 'Content-Type': 'application/json', 'X-Zigmon-Client': '192.168.40.10'}
    if session:
        h['X-Zigmon-Session'] = session
    req = urllib.request.Request('http://127.0.0.1:%d%s' % (API_PORT, path), headers=h,
                                 data=None if body is None else json.dumps(body).encode(),
                                 method='GET' if body is None else 'POST')
    try:
        with urllib.request.urlopen(req, timeout=40) as r:
            return r.status, json.loads(r.read() or b'{}')
    except urllib.error.HTTPError as e:
        return e.code, json.loads(e.read() or b'{}')


try:
    d.account_add('owner', 'admin', 'owner pass 12', must_change=False, quiet=True)
    S = call('/api/auth/login', {'name': 'owner', 'password': 'owner pass 12'})[1].get('token') or ''
    check(S, 'signed in')
    for gw, port, name in ((wroom, GW1_PORT, 'Shed gateway'), (s3, GW2_PORT, 'Porch gateway')):
        code, out = call('/api/esp', {'action': 'pair', 'address': '127.0.0.1:%d' % port, 'code': gw.new_code(),
                                      'fingerprint': gw.fingerprint, 'confirmed': True, 'name': name}, S)
        check(code == 200, 'pairing %s: %s %r' % (name, code, out))
    lean = getattr(d, '_esp_lean', lambda row: False)
    check(until(lambda: lean(d.esp_row(GW1)) and not lean(d.esp_row(GW2)), 15),
          'the WROOM-32 is lean (its hello says esp32-wroom32), the ESP32-S3 is not')

    print('the WROOM-32: its events asked with wait=0, every few seconds; the ESP32-S3 long-polls')
    t_from = time.time()
    time.sleep(2 * LEAN_S + 1.5)
    evw = [r for r in REC[GW1] if r[0] >= t_from and '/events' in r[3]]
    check(len(evw) >= 2 and all('wait=0' in r[3] for r in evw), 'the WROOM-32 asked with wait=0: %r' % [r[3] for r in evw])
    gaps = [b[0] - a[0] for a, b in zip(evw, evw[1:])]
    check(gaps and min(gaps) >= LEAN_S - 0.5, 'its asks spaced by ESP_LEAN_POLL_S: %r' % gaps)
    check(all(r[1] - r[0] < 2.0 for r in evw), 'none held: %r' % [round(r[1] - r[0], 2) for r in evw])
    evs = [p for p in ASKED[GW2] if '/events' in p]
    check(evs and all('wait=25' in p for p in evs), 'the ESP32-S3 keeps its long poll: %r' % evs[:3])

    print('ZIGMon\'s calls to the WROOM-32 one at a time')
    with LK:
        LIVE[GW1][1] = LIVE[GW1][0]
        LIVE[GW2][1] = LIVE[GW2][0]
    outs = []
    th = [threading.Thread(target=lambda g=g: outs.append(call('/api/esp', {'action': 'detect', 'id': g}, S)))
          for g in (GW1, GW1, GW1, GW2, GW2, GW2)]
    for t in th:
        t.start()
    for t in th:
        t.join(60)
    check(len(outs) == 6 and all(o[0] == 200 for o in outs), 'six Detects answered: %r' % [o[0] for o in outs])
    check(LIVE[GW1][1] == 1, 'the WROOM-32 never had two of ZIGMon\'s requests at once: %d' % LIVE[GW1][1])
    check(LIVE[GW2][1] >= 2, 'the ESP32-S3 had them side by side (its long poll beside the Detects): %d' % LIVE[GW2][1])
finally:
    for g in (wroom, s3):
        try:
            g.stop()
        except Exception:                                   # noqa: BLE001
            pass
print('%d failed' % len(bad) if bad else 'all good')
sys.exit(1 if bad else 0)
