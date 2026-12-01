#!/usr/bin/env python3
"""Settings - Messages - Desktop app: the overview in ZIGMon Notifier's tray menu.

  * a permission of its own on a key ("overview"), off as a key is made, switched on and off by an
    administrator (create / update), anything but true or false refused, said in the keys view and
    in the events;
  * it rides on hello - the request the app already makes when its menu opens and every two
    minutes - so there is no road of its own: without the permission hello carries no "overview"
    at all (the app then shows no section), and no other road carries it either;
  * the power now of the metered sockets and lights, with the last hour minute by minute;
  * the batteries at or below battery_warn (the line the device health uses), lowest first, at
    most five, with the count of all;
  * the devices ZIGMon calls offline (bridge offline, silent past stale_crit_min, never heard),
    at most five, with the count; a network client, a group or an unplugged optional socket is not;
  * the standing alerts, newest first, at most five, with their count, level and time;
  * names only: no IEEE, IP or MAC address in the overview - an alert's words are scrubbed too;
  * the key only in X-Zigmon-Notifier: a wrong one is 401, and switched off it is 403.

    python3 test/review563_tray_overview.py < /dev/null

Ports 20630-20631. Every name and secret here is made up.
"""
import json
import re
import sys
import tempfile
import time
import urllib.error
import urllib.request
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent
W = Path(tempfile.mkdtemp(prefix='zigmon-ntfoverview-'))
API_PORT = 20630
bad = []


def check(ok, what):
    if not ok:
        bad.append(what)
        print('  FAILED: ' + what)
    return ok


sys.argv = ['zigmon']
sys.path.insert(0, str(HERE))
import zigmon                                               # noqa: E402

zigmon.log = lambda *a, **k: None
zigmon.load_config()
(W / 'state').mkdir()
zigmon.CONFIG.update({
    'db_file': str(W / 'z.db'), 'api_port': API_PORT, 'api_host': '127.0.0.1', 'token_file': str(W / 'token'),
    'pin': '', 'sensors': [], 'plugs': [], 'mqtt_host': '', 'log_file': '', 'state_dir': str(W / 'state'),
    'debug': 0, 'blacklist': 0, 'public_view': False, 'battery_warn': 30, 'battery_crit': 15,
    'stale_warn_min': 180, 'stale_crit_min': 1500})
d = zigmon.Daemon()
d.notify = lambda message, *a, **k: None
api = zigmon.ApiServer(d)
api.start()
time.sleep(0.3)


def call(path, body=None, session=None, key=None, client='192.168.40.10', timeout=30):
    headers = {'X-Zigmon-Token': d.token, 'Content-Type': 'application/json', 'X-Zigmon-Client': client}
    if session:
        headers['X-Zigmon-Session'] = session
    if key is not None:
        headers['X-Zigmon-Notifier'] = key
    if body is not None and session:
        body = dict(body, session=session)
    req = urllib.request.Request('http://127.0.0.1:%d%s' % (API_PORT, path), headers=headers,
                                 data=None if body is None else json.dumps(body).encode(),
                                 method='GET' if body is None else 'POST')
    try:
        with urllib.request.urlopen(req, timeout=timeout) as r:
            return r.status, json.loads(r.read() or b'{}')
    except urllib.error.HTTPError as e:
        return e.code, json.loads(e.read() or b'{}')


def report(name, payload):
    d.handle_zigbee(name, json.dumps(payload).encode())


ADDRESS = re.compile(r'0x[0-9a-f]{12,16}|(?<![\d.])\d{1,3}(?:\.\d{1,3}){3}(?![\d.])|([0-9a-f]{2}[:-]){5}[0-9a-f]{2}', re.I)

try:
    d.account_add('owner', 'admin', 'owner pass 12', must_change=False, quiet=True)
    d.account_add('jana', 'operator', 'jana pass 12', must_change=False, quiet=True)
    S = call('/api/auth/login', {'name': 'owner', 'password': 'owner pass 12'})[1].get('token') or ''
    SO = call('/api/auth/login', {'name': 'jana', 'password': 'jana pass 12'})[1].get('token') or ''
    check(S and SO, 'could not sign in')
    call('/api/notifier/keys', {'action': 'enable'}, session=S)

    # ---- the house: made-up sensors, some low, some gone ------------------------------------
    devs = [('0x00158d00aa000001', 'Door Front', {'contact': {}}, {'contact': True, 'battery': 12}),
            ('0x00158d00aa000002', 'Motion Hall', {'occupancy': {}}, {'occupancy': False, 'battery': 25}),
            ('0x00158d00aa000003', 'Leak Bath', {'water_leak': {}}, {'water_leak': False, 'battery': 30}),
            ('0x00158d00aa000004', 'Thermo Attic', {'temperature': {}}, {'temperature': 18.5, 'battery': 31}),
            ('0x00158d00aa000005', 'Window Kids', {'contact': {}}, {'contact': True, 'battery': 5}),
            ('0x00158d00aa000006', 'Thermo Cellar', {'temperature': {}}, {'temperature': 11.0, 'battery': 20}),
            ('0x00158d00aa000007', 'Smoke Kitchen', {'smoke': {}}, {'smoke': False, 'battery.percent': 8}),
            ('0x00158d00aa000008', 'Window Office', {'contact': {}}, {'contact': True, 'battery': 28}),
            ('0x00158d00aa000009', 'Thermo Garage', {'temperature': {}}, {'temperature': 9.0, 'battery': 90}),
            ('0x00158d00aa00000a', 'Motion Porch', {'occupancy': {}}, {'occupancy': False, 'battery': 70}),
            ('0x00158d00aa00000b', 'Never Heard', {'temperature': {}}, None)]
    for ident, name, exposes, first in devs:
        d.store.upsert_device({'id': ident, 'name': name, 'source': 'zigbee', 'kind': 'EndDevice', 'exposes': exposes})
        d.names[name] = ident
        if first is not None:
            report(name, first)
    # a network client (an address for a name) - never in the overview, offline or not
    d.store.upsert_device({'id': 'wifi:aa:bb:cc:dd:ee:01', 'name': '192.168.40.77', 'source': 'wifi', 'kind': 'Client'})
    # gone: silent for two days (past stale_crit_min), and one the bridge says is offline
    d.live['0x00158d00aa000009']['ts'] = time.time() - 2 * 86400
    d.live['0x00158d00aa00000a']['availability'] = 'offline'
    d.live['0x00158d00aa00000a']['ts'] = time.time() - 600

    # the power: two metered sockets, and the last hour as note_power keeps it
    d.plugs = {'Kettle': object(), 'Lamp Desk': object()}
    d.power_now = lambda: {'total': 1234.5, 'sockets': 1200.0, 'lights': 34.5, 'sockets_on': 1, 'lights_on': 1}
    m = int(time.time() // 60)
    d._power_minutes = [[m - 90, 50.0]] + [[m - i, 100.0 + i] for i in range(59, -1, -1)]

    # standing alerts, one of them naming an address
    d.store.set_meta('active_alerts', json.dumps([
        {'id': 'a1', 'ts': int(time.time()) - 7200, 'text': 'Water at Leak Bath', 'message': ''},
        {'id': 'a2', 'ts': int(time.time()) - 60, 'text': 'Gateway 192.168.40.9 (aa:bb:cc:dd:ee:ff) is gone',
         'message': ''},
        {'id': 'a3', 'ts': int(time.time()) - 600, 'text': 'Smoke in Smoke Kitchen', 'message': ''},
        {'id': 'a4', 'ts': int(time.time()) - 3000, 'text': 'Door Front open at night', 'message': ''},
        {'id': 'a5', 'ts': int(time.time()) - 5000, 'text': 'Motion Hall while away', 'message': ''},
        {'id': 'a6', 'ts': int(time.time()) - 9000, 'text': 'The oldest one', 'message': ''}]))

    print('a key is made without it')
    code, out = call('/api/notifier/keys', {'action': 'create', 'name': 'Office PC'}, session=S)
    KEY, KID = out.get('key') or '', out.get('id') or ''
    check(code == 200 and KEY.startswith('zmn_'), 'no key: %s %r' % (code, out))
    code, view = call('/api/notifier/keys', session=S)
    row = next((k for k in view.get('keys') or [] if k['id'] == KID), {})
    check('overview' not in row, 'the keys view says an overview for a key without: %r' % row.get('overview'))
    code, hello = call('/api/notifier/hello', key=KEY)
    check(code == 200 and hello.get('ok'), 'hello: %s %r' % (code, hello))
    check('overview' not in hello, 'hello carries the overview for a key not granted it')
    for road in ('sensors', 'wait?after=0&boot=x', 'update', 'overview'):
        d.NOTIFIER_WAIT_S = 0.2
        code, out = call('/api/notifier/' + road, key=KEY)
        check('overview' not in out and 'batteries' not in json.dumps(out), '%s carries the overview' % road)
    d.NOTIFIER_WAIT_S = 25.0

    print('only an administrator grants it, and only true or false')
    code, out = call('/api/notifier/keys', {'action': 'update', 'id': KID, 'overview': True}, session=SO)
    check(code == 403, 'an operator granted the overview: %s' % code)
    code, out = call('/api/notifier/keys', {'action': 'update', 'id': KID, 'overview': 'yes'}, session=S)
    check(code == 400 and 'overview' in str(out.get('error')), 'overview "yes" taken: %s %r' % (code, out))
    code, out = call('/api/notifier/keys', {'action': 'update', 'id': KID, 'overview': True}, session=S)
    check(code == 200, 'not granted: %s %r' % (code, out))
    row = next((k for k in call('/api/notifier/keys', session=S)[1].get('keys') or [] if k['id'] == KID), {})
    check(row.get('overview') is True, 'the keys view does not say it is on')
    d.store.flush(10)
    check('overview in the tray' in json.dumps(d.store.events(limit=50), default=str), 'the grant is not in the events')

    print('hello carries it')
    code, hello = call('/api/notifier/hello', key=KEY)
    ov = hello.get('overview') or {}
    check(code == 200 and isinstance(ov, dict) and ov, 'no overview in hello: %r' % hello)

    p = ov.get('power') or {}
    check(p.get('w') == 1234.5 and p.get('on') == 2 and p.get('metered') == 2, 'the power: %r' % p)
    hist = p.get('history') or []
    check(len(hist) == 60 and hist[-1][1] == 100.0 and hist[0][1] == 159.0,
          'the last hour, minute by minute (the 90-minute-old one left out): %r' % hist[:3])
    check(all(isinstance(x, list) and len(x) == 2 for x in hist), 'the history is not [time, watts]')

    b = ov.get('batteries') or {}
    check(b.get('below') == 30, 'the battery line is not battery_warn: %r' % b.get('below'))
    # 12, 25, 30 (at the line counts), 5, 20, 8 (battery.percent), 28 - not 31, 90, 70
    check(b.get('count') == 7, 'the low batteries counted: %r' % b.get('count'))
    check([(x['name'], x['pct']) for x in b.get('devices') or []] ==
          [('Window Kids', 5), ('Smoke Kitchen', 8), ('Door Front', 12), ('Thermo Cellar', 20), ('Motion Hall', 25)],
          'the five lowest, lowest first: %r' % b.get('devices'))

    o = ov.get('offline') or {}
    names = [x['name'] for x in o.get('devices') or []]
    check(o.get('count') == 3 and set(names) == {'Thermo Garage', 'Motion Porch', 'Never Heard'},
          'the offline devices: %r' % o)
    check(names[0] == 'Never Heard' and names[1] == 'Thermo Garage', 'the longest gone not first: %r' % names)
    check('192.168.40.77' not in json.dumps(ov), 'a network client is among the devices')

    a = ov.get('alerts') or {}
    items = a.get('items') or []
    check(a.get('count') == 6 and len(items) == 5, 'the alerts: count %r, %d shown' % (a.get('count'), len(items)))
    check([x.get('at') for x in items] == sorted([x.get('at') for x in items], reverse=True),
          'the alerts are not newest first')
    check('gone' in items[0]['text'] and items[-1]['text'] == 'Water at Leak Bath' and
          all(x['text'] != 'The oldest one' for x in items), 'the five newest: %r' % [x['text'] for x in items])
    check(all(x.get('level') == 'crit' for x in items), 'a standing alert is not critical')

    blob = json.dumps(ov)
    check(not ADDRESS.search(blob), 'an address in the overview: %s' % (ADDRESS.search(blob).group(0)
                                                                         if ADDRESS.search(blob) else ''))
    check(all(ident not in blob for ident, *_ in devs), 'a device id in the overview')

    print('held a few seconds for every app, and cheap')
    t0 = time.perf_counter()
    for _ in range(50):
        d.notifier_overview()
    check(time.perf_counter() - t0 < 0.05, 'fifty overviews within the hold took %.3f s' % (time.perf_counter() - t0))
    d.__dict__.pop('_ntf_overview_held', None)
    t0 = time.perf_counter()
    d.notifier_overview()
    built = time.perf_counter() - t0
    print('  built afresh in %.1f ms for %d devices' % (built * 1000, len(d.store.devices())))
    check(built < 0.25, 'the overview took %.3f s to build' % built)

    print('an older app\'s fields are as they were')
    check(all(k in hello for k in ('ok', 'api', 'server', 'version', 'key', 'boot', 'seq', 'sms', 'tv')),
          'hello lost a field: %r' % sorted(hello))

    print('without the key, or with a wrong one: nothing')
    code, out = call('/api/notifier/hello')
    check(code == 401 and 'overview' not in out, 'hello without a key: %s' % code)
    code, out = call('/api/notifier/hello', key='zmn_' + 'q' * 40)
    check(code == 401 and 'overview' not in out, 'hello with a wrong key: %s' % code)

    print('taken back: gone from hello')
    code, out = call('/api/notifier/keys', {'action': 'update', 'id': KID, 'overview': False}, session=S)
    check(code == 200, 'not taken back: %s %r' % (code, out))
    code, hello = call('/api/notifier/hello', key=KEY)
    check(code == 200 and 'overview' not in hello, 'still in hello once taken back')
    check('overview' not in next(r for r in d.notifier_keys() if r['id'] == KID), 'the key still holds the flag')

    print('a key made with it; no plugs: no power')
    code, out = call('/api/notifier/keys', {'action': 'create', 'name': 'Den PC', 'overview': True}, session=S)
    K2 = out.get('key') or ''
    d.plugs = {}
    d.__dict__.pop('_ntf_overview_held', None)            # held a few seconds: every app asks at once
    code, hello = call('/api/notifier/hello', key=K2)
    ov = hello.get('overview') or {}
    check(code == 200 and ov and ov.get('power') is None, 'the power without a metered socket: %r' % ov.get('power'))
    check((ov.get('batteries') or {}).get('count') == 7, 'the second key sees another house')

    print('a standing alert goes to the apps granted the overview, with where it is on the dashboard')
    check(zigmon.Daemon.alert_link({'id': 'ab12cd34'}) == '#alerts/ab12cd34', 'alert_link')
    check(zigmon.Daemon.alert_link({'id': 'https://evil.example/x'}) == '#alerts', 'alert_link took a whole address')
    check(zigmon.Daemon.alert_link({}) == '#alerts', 'alert_link without an id')
    code, h2 = call('/api/notifier/hello', key=K2)
    code, h1 = call('/api/notifier/hello', key=KEY)               # KEY: the overview taken back above
    d.NOTIFIER_WAIT_S = 1.0
    row = {'id': 'gwsniff1', 'name': 'Sniffer Attic', 'enabled': True}
    d._esp_wifi_alert(row, {'kind': 'evil_twin', 'level': 'warn', 'mac': 'AA:BB:CC:00:11:22',
                            'text': 'evil twin of HomeNet from AA:BB:CC:00:11:22 on channel 6'})
    code, out = call('/api/notifier/wait?after=%d&boot=%s' % (h2['seq'], h2['boot']), key=K2, timeout=10)
    evs = [e for e in out.get('events') or [] if e.get('kind') == 'alert']
    check(code == 200 and len(evs) == 1, 'the evil twin did not reach the app: %s %r' % (code, out))
    ev = evs[0] if evs else {}
    al = ev.get('alert') or {}
    standing = [x for x in d.active_alerts() if x.get('kind') == 'evil_twin']
    check(len(standing) == 1, 'the evil twin is not a standing alert: %r' % d.active_alerts()[-1:])
    sid = standing[0]['id'] if standing else '?'
    check(al.get('link') == '#alerts/' + sid and al.get('id') == sid, 'the link: %r' % al)
    check(al.get('level') == 'crit' and al.get('kind') == 'evil_twin' and 'Evil twin' in str(ev.get('name')),
          'an evil twin is not critical: %r' % ev)
    check(not ADDRESS.search(json.dumps(ev)), 'an address in the alert the app gets: %r' % ev)
    check(ev.get('device') == 'zigmon-alert', 'the alert names a device: %r' % ev.get('device'))
    code, out = call('/api/notifier/wait?after=%d&boot=%s' % (h1['seq'], h1['boot']), key=KEY, timeout=10)
    check(not [e for e in out.get('events') or [] if e.get('kind') == 'alert'], 'a key without the overview got the alert')
    print('the same alert said again: no second card')
    code, h2 = call('/api/notifier/hello', key=K2)
    d.raise_alert(standing[0]['text'] if standing else 'x', kind='evil_twin')
    code, out = call('/api/notifier/wait?after=%d&boot=%s' % (h2['seq'], h2['boot']), key=K2, timeout=10)
    check(not out.get('events'), 'an alert already standing went to the app again: %r' % out.get('events'))
    code, h2 = call('/api/notifier/hello', key=K2)
    sid = [x for x in d.active_alerts() if x.get('kind') == 'evil_twin'][0]['id']
    check(any(x.get('link') == '#alerts/' + sid for x in (h2.get('overview') or {}).get('alerts', {}).get('items') or []),
          'the overview\'s alert has no link')
    d.NOTIFIER_WAIT_S = 25.0

    print('switched off: 403')
    call('/api/notifier/keys', {'action': 'disable'}, session=S)
    code, out = call('/api/notifier/hello', key=K2)
    check(code == 403 and 'overview' not in out, 'hello while off: %s' % code)
finally:
    try:
        api.stop()
    except Exception:
        pass

print('\n%d problem(s)' % len(bad) if bad else '\nall well')
sys.exit(1 if bad else 0)
