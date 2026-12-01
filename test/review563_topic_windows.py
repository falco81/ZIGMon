#!/usr/bin/env python3
"""5.63: the topic windows of the desktop app (ZIGMon Notifier 1.4.7) - GET /api/notifier/topic/<name> and
POST /api/notifier/topic/ack, opened from a Stream Deck key on the same computer.

  * a key's "topics" block - view, ack - is off on every key until an administrator grants it (an operator
    cannot); hello says it ("topics": view, ack, list); the keys' view shows it only once granted;
  * refused without it: every topic 403 (nothing of the house in the answer), the acknowledgement 403;
  * granted: security (the standing alerts newest first with a link into the dashboard, the last 24 h hour by
    hour, the sources - Suricata, the Wi-Fi sniffer, ZIGMon - the evil twin's details), openings (open first,
    the room, since when, a window told from a door, the heating losing heat, the recent opens and closes),
    batteries (lowest first, the bands, a forecast from the hourly table's trend), zigbee (offline first, the
    link quality, the parent), power (the total, each socket, the last hour and day), heating (each room's
    temperature, target, mode);
  * never an IP address, a MAC, a Zigbee id or a phone number in any answer;
  * an unknown topic 404, a malformed road 400, GET of topic/ack 405;
  * acknowledging: only with topics.ack (which implies view), one alert by its id, never all; an unknown id
    404, a malformed one 400; the event names the app;
  * the master switch off: 403; a wrong key 401;
  * each topic is put together at most every 2 s, whoever asks.

    python3 test/review563_topic_windows.py < /dev/null

Port 21980. Every name, key and address here is made up.
"""
import json
import re
import socket
import threading
import sys
import tempfile
import time
import urllib.error
import urllib.request
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent
W = Path(tempfile.mkdtemp(prefix='zigmon-topics-'))
API_PORT = 21980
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


if not port_free(API_PORT):
    print('port %d stays busy' % API_PORT)
    sys.exit(2)

sys.argv = ['zigmon']
sys.path.insert(0, str(HERE))
import zigmon                                               # noqa: E402

LOG = []
zigmon.log = lambda msg, level='info', *a, **k: LOG.append('%s %s' % (level, msg))
zigmon.load_config()
(W / 'state').mkdir()
zigmon.CONFIG.update({
    'db_file': str(W / 'z.db'), 'api_port': API_PORT, 'api_host': '127.0.0.1', 'token_file': str(W / 'token'),
    'pin': '', 'sensors': [], 'plugs': [], 'mqtt_host': '', 'log_file': '', 'state_dir': str(W / 'state'),
    'debug': 0, 'blacklist': 0, 'public_view': False, 'deck_dir': str(W / 'nodeck'), 'notifier_dir': str(W / 'noapp'),
    'heating_enforce': 'never'})

d = zigmon.Daemon()
d.notify = lambda *a, **k: None
d.heating_apply = lambda *a, **k: None
d._ntf_setup()
threading.Thread(target=d.rule_worker, daemon=True).start()      # the edges reach the ring through it

LIVING, BED = 'r1', 'r2'
BULB, TEMP, DOOR, WIN, ROUTER = ('0x00158d0003000101', '0x00158d0003000102', '0x00158d0003000103',
                                 '0x00158d0003000104', '0x00158d0003000105')


def report(name, payload):
    d.handle_zigbee(name, json.dumps(payload).encode())


for ident, name, kind, exposes in (
        (BULB, 'Zarovka', 'EndDevice', {'state': {'access': 7, 'type': 'binary'}}),
        (TEMP, 'Teplomer', 'EndDevice', {'temperature': {'access': 1, 'type': 'numeric', 'unit': '°C'}}),
        (DOOR, 'Vchodove dvere', 'EndDevice', {'contact': {'access': 1, 'type': 'binary'}}),
        (WIN, 'Okno loznice', 'EndDevice', {'contact': {'access': 1, 'type': 'binary'}}),
        (ROUTER, 'Zasuvka chodba', 'Router', {'state': {'access': 7, 'type': 'binary'}})):
    d.store.upsert_device({'id': ident, 'name': name, 'source': 'zigbee', 'kind': kind, 'exposes': exposes})
    d.names[name] = ident
report('Zarovka', {'state': 'ON', 'linkquality': 120})
report('Teplomer', {'temperature': 18.5, 'battery': 12, 'linkquality': 40})
report('Vchodove dvere', {'contact': False, 'battery': 55, 'linkquality': 90})   # open, since before ZIGMon heard
report('Okno loznice', {'contact': True, 'battery': 90, 'linkquality': 150})
report('Zasuvka chodba', {'state': 'ON', 'linkquality': 200})
d.set_availability(BULB, 'online', 'Zarovka')
d.set_availability(BULB, 'offline', 'Zarovka')
# (5.65) the network map: the thermometer talks through the hall socket (a router), the socket through the coordinator
d.parents = {TEMP: {'parent': ROUTER, 'parent_type': 'Router', 'lqi': 77, 'ts': int(time.time())},
             ROUTER: {'parent': 'gw:coordinator', 'parent_type': 'Coordinator', 'lqi': 201, 'ts': int(time.time()),
                      'relation': 'neighbour'}}
# (5.65) an ESP32 gateway for the Gateways window: online, on Wi-Fi, weak signal (its address and MAC must never show)
d.store.set_meta('esp_gateways', json.dumps([{'id': 'a1b2c3d4e5f6', 'name': 'Hall gateway', 'host': '192.0.2.44',
    'hello': {'fw': '1.3.4', 'board': 'slzb-06mg26u', 'net': 'wifi', 'rssi': -84, 'uptime': 7200, 'mac_tail': 'e5:f6',
              'hostname': 'zgw-hall'}, 'described': {'modules': [{'id': 'efr32radio', 'name': 'EFR32 radio'},
                                                                 {'id': 'wifisniff', 'name': 'Wi-Fi sniffer', 'enabled': False}]}}]))
rt = d._esp_rt_of('a1b2c3d4e5f6')
rt.update({'online': True, 'last_ok': time.time(), 'states': {'health.diag': {'attrs': {'heap_free': 180000}},
                                                              'efr32radio.status': {'value': 'running'}}})
d.store.set_meta('rooms', json.dumps([{'id': LIVING, 'name': 'Obývák'}, {'id': BED, 'name': 'Ložnice'}]))
d.store.set_meta('room_of', json.dumps({BULB: LIVING, DOOR: LIVING, TEMP: BED, WIN: BED, 'Zasuvka': BED}))
d.store.set_meta('heating', json.dumps({'enabled': True, 'rooms': {
    LIVING: {'mode': 'eco'}, BED: {'mode': 'comfort', 'thermometer': TEMP, 'window_stop': False}}}))
d.store.set_meta('managed', json.dumps({'plugs': [
    {'name': 'Lampa', 'host': '127.0.0.1:1', 'switch_id': 0, 'kind': 'plug', 'role': 'light', 'host_state': 'enabled'},
    {'name': 'Zasuvka', 'host': '127.0.0.1:2', 'switch_id': 0, 'kind': 'plug', 'host_state': 'enabled'}], 'sensors': []}))
d.reload_devices()
d.plugs['Lampa'].flat = {'switch.output': False, 'switch.apower': 0.0}
d.plugs['Zasuvka'].flat = {'switch.output': True, 'switch.apower': 1835.5}
for p in d.plugs.values():
    p.error = None
d.live['plug:Zasuvka'] = {'payload': {'switch.apower': 1835.5}, 'ts': time.time()}
d.live['plug:Lampa'] = {'payload': {'switch.apower': 0.0}, 'ts': time.time()}
now_min = int(time.time() // 60)
d._power_minutes = [[now_min - 2, 1200.0], [now_min - 1, 1500.0], [now_min, 1835.5]]
# the battery's trend: the hourly table, 10 days down from 22 % to 12 % (1 % a day: some 12 days left)
with d.store.lock:
    t0 = int(time.time()) - 10 * 86400
    for h in range(0, 10 * 24 + 1, 6):
        d.store.db.execute('INSERT OR REPLACE INTO samples_hourly (ts, device, key, n, avg, min, max) VALUES (?,?,?,?,?,?,?)',
                           (t0 + h * 3600, TEMP, 'battery', 1, 22.0 - h / 24.0, 0, 0))
    d.store.db.commit()
d.raise_alert('Suricata: a port scan from 203.0.113.77 against aa:bb:cc:dd:ee:ff (evil.example.com)')
d.raise_alert('Water leak in the bathroom - call +420 777 123 456')
d.store.add_event('security', 'ESP32 gateway Hall, Wi-Fi: evil twin of "Domov" from AA:BB:CC:DD:EE:01 on channel 6',
                  'crit', 'esp:c0ffee')
d.store.add_event('security', 'Suricata IDS: 12 alerts from 198.51.100.9 in a minute', 'warn')
d.store.add_event('security', 'the PIN changed', 'info')
d.store.add_event('security', 'old one, two days ago', 'crit', ts=int(time.time()) - 2 * 86400)
d.store.flush(10)

api = zigmon.ApiServer(d)
api.start()
time.sleep(0.3)


def call(path, body=None, session=None, key=None, method=None):
    headers = {'X-Zigmon-Token': d.token, 'Content-Type': 'application/json', 'X-Zigmon-Client': '192.168.40.10'}
    if session:
        headers['X-Zigmon-Session'] = session
        if body is not None:
            body = dict(body, session=session)
    if key is not None:
        headers['X-Zigmon-Notifier'] = key
    req = urllib.request.Request('http://127.0.0.1:%d%s' % (API_PORT, path), headers=headers,
                                 data=None if body is None else json.dumps(body).encode(),
                                 method=method or ('GET' if body is None else 'POST'))
    try:
        with urllib.request.urlopen(req, timeout=30) as r:
            return r.status, json.loads(r.read() or b'{}')
    except urllib.error.HTTPError as e:
        raw = e.read() or b'{}'
        try:
            return e.code, json.loads(raw)
        except ValueError:
            return e.code, {'error': raw.decode('utf-8', 'replace')[:300]}


def events():
    d.store.flush(10)
    with d.store.lock:
        return [r[0] for r in d.store.db.execute('SELECT detail FROM events ORDER BY id').fetchall()]


LEAKS = [re.compile(p) for p in (r'\b\d{1,3}(?:\.\d{1,3}){3}\b', r'(?i)\b(?:[0-9a-f]{2}:){5}[0-9a-f]{2}\b',
                                   r'0x00158d', r'777 ?123 ?456', r'example\.com')]
TOPICS = ('security', 'openings', 'batteries', 'zigbee', 'power', 'heating')

try:
    d.account_add('owner', 'admin', 'owner pass 12', must_change=False, quiet=True)
    d.account_add('jana', 'operator', 'jana pass 12', must_change=False, quiet=True)
    S = call('/api/auth/login', {'name': 'owner', 'password': 'owner pass 12'})[1].get('token') or ''
    SO = call('/api/auth/login', {'name': 'jana', 'password': 'jana pass 12'})[1].get('token') or ''
    check(S and SO, 'the sign-ins')

    print('a key: the topic windows off until granted')
    call('/api/notifier/keys', {'action': 'enable'}, S)
    # switching the app on starts its ring afresh: the window is opened after it, an edge in the ring
    report('Okno loznice', {'contact': False, 'battery': 90, 'linkquality': 150})
    code, out = call('/api/notifier/keys', {'action': 'create', 'name': 'Office PC'}, S)
    KEY, KID = out.get('key') or '', out.get('id') or ''
    check(code == 200 and KEY.startswith('zmn_'), 'the key made: %s %r' % (code, out))
    row = next((r for r in d.notifier_keys() if r['id'] == KID), {})
    check('topics' not in row, 'a new key carries a topics block: %r' % row.get('topics'))
    code, out = call('/api/notifier/hello', key=KEY)
    check(code == 200 and out.get('topics') == {'view': False, 'ack': False, 'list': list(TOPICS)},
          'hello before: %s %r' % (code, out.get('topics')))
    for t in TOPICS:
        code, out = call('/api/notifier/topic/' + t, key=KEY)
        check(code == 403 and out.get('allowed') is False and 'Topic windows' in out.get('error', '')
              and set(out) <= {'ok', 'allowed', 'error'}, 'topic %s before: %s %r' % (t, code, out))
    alert_id = d.active_alerts()[-1]['id']
    code, out = call('/api/notifier/topic/ack', {'id': alert_id}, key=KEY)
    check(code == 403 and len(d.active_alerts()) == 2, 'an acknowledgement before: %s %r' % (code, out))
    code, out = call('/api/notifier/keys', session=S)
    kv = next((x for x in out.get('keys') or [] if x['id'] == KID), {})
    check(kv and 'topics' not in kv, 'the keys view says topics before it is granted: %r' % kv)
    code, out = call('/api/notifier/keys', {'action': 'update', 'id': KID, 'topics': {'view': True}}, SO)
    check(code == 403 and not d.notifier_topic_flags(d.notifier_key_by_id(KID))['view'],
          'granted by an operator: %s %r' % (code, out))
    for wrong in ({'view': 'yes'}, {'look': True}, ['view'], 'everything'):
        code, out = call('/api/notifier/keys', {'action': 'update', 'id': KID, 'topics': wrong}, S)
        check(code == 400, 'a topics block that is none %r: %s %r' % (wrong, code, out))

    print('view granted')
    code, out = call('/api/notifier/keys', {'action': 'update', 'id': KID, 'topics': {'view': True}}, S)
    check(code == 200, 'granted: %s %r' % (code, out))
    check(any('topic windows' in e for e in events()), 'the event says so: %r' % events()[-2:])
    code, out = call('/api/notifier/keys', session=S)
    kv = next((x for x in out.get('keys') or [] if x['id'] == KID), {})
    check(kv.get('topics') == {'view': True, 'ack': False}, 'the keys view once granted: %r' % kv.get('topics'))
    code, out = call('/api/notifier/hello', key=KEY)
    check(out.get('topics') == {'view': True, 'ack': False, 'list': list(TOPICS)}, 'hello now: %r' % out.get('topics'))
    got = {}
    for t in TOPICS:
        code, out = call('/api/notifier/topic/' + t, key=KEY)
        check(code == 200 and out.get('ok') is True and out.get('topic') == t and isinstance(out.get('at'), int),
              'topic %s: %s %r' % (t, code, str(out)[:300]))
        raw = json.dumps(out, ensure_ascii=False)
        for rx in LEAKS:
            check(not rx.search(raw), 'topic %s leaks %s: %s' % (t, rx.pattern, rx.search(raw)))
        got[t] = out

    s = got['security']
    check([a['text'][:5] for a in s['alerts']] == ['Water', 'Suric'], 'the alerts, newest first: %r' % s['alerts'])
    check(all(a['link'] == '#alerts/' + a['id'] and a['severity'] == 'crit' for a in s['alerts']), 'the links: %r' % s['alerts'])
    check(s['alerts'][1]['source'] == 'suricata' and s['alerts'][0]['source'] == 'zigmon', 'the alerts\' sources')
    check(s['can_ack'] is False and s['level'] == 'crit', 'can_ack / level: %r %r' % (s['can_ack'], s['level']))
    # (the first account's own warning is a security event of ZIGMon's too: counted as such)
    check(len(s['hours']) == 24 and s['hours'][23][0] == 1 and s['hours'][23][1] >= 1
          and sum(c + w for c, w in s['hours'][:23]) == 0, 'the hours: %r' % s['hours'])
    check(s['sources']['suricata'] == 1 and s['sources']['sniffer'] == 1, 'the sources: %r' % s['sources'])
    check({(e['source'], e['level']) for e in s['events']} >= {('sniffer', 'crit'), ('suricata', 'warn')}
          and not any('PIN changed' in e['text'] or 'two days' in e['text'] for e in s['events']), 'the events: %r' % s['events'])
    check(len(s['evil_twin']) == 1 and s['evil_twin'][0]['gateway'] == 'Hall' and 'evil twin' in s['evil_twin'][0]['text'],
          'the evil twin: %r' % s['evil_twin'])

    o = got['openings']
    check(o['open'] == 2 and o['sensors_n'] == 2, 'openings counted: %r' % o)
    names = [x['name'] for x in o['sensors']]
    check(names == ['Vchodove dvere', 'Okno loznice'] or names == ['Okno loznice', 'Vchodove dvere'], 'open first: %r' % names)
    win = next(x for x in o['sensors'] if x['name'] == 'Okno loznice')
    door = next(x for x in o['sensors'] if x['name'] == 'Vchodove dvere')
    check(win['kind'] == 'window' and door['kind'] == 'door', 'a window and a door: %r %r' % (win, door))
    check(win['room'] == 'Ložnice' and win['open'] is True and isinstance(win['since'], int)
          and time.time() - win['since'] < 60, 'the window: %r' % win)
    check(o['recent'] and o['recent'][0]['name'] == 'Okno loznice' and o['recent'][0]['open'] is True,
          'the recent ones: %r' % o['recent'])

    b = got['batteries']
    check([x['pct'] for x in b['devices']] == sorted(x['pct'] for x in b['devices']) and b['devices'][0]['pct'] == 12,
          'lowest first: %r' % b['devices'])
    check(b['devices'][0]['band'] == 'crit' and b['low'] >= 1, 'the bands: %r' % b['devices'][0])
    fc = b['devices'][0]['forecast_days']
    check(isinstance(fc, int) and 9 <= fc <= 15, 'the forecast from the trend: %r' % fc)
    check(all(x['forecast_days'] is None for x in b['devices'][1:]), 'no trend, no forecast')

    z = got['zigbee']
    check(z['offline_n'] >= 1 and z['devices'][0]['name'] == 'Zarovka' and z['devices'][0]['online'] is False,
          'offline first: %r' % z['devices'][:2])
    onl = [x for x in z['devices'] if x['online']]
    check([x['lqi'] for x in onl] == sorted(x['lqi'] for x in onl), 'then weakest first: %r' % onl)
    check(any(x['role'] == 'router' for x in z['devices']), 'a router: %r' % z['devices'])
    # (5.65) the map's ids and links: opaque, the thermometer to the socket, the socket to the coordinator
    byname = {x['name']: x for x in z['devices']}
    check(all(re.match(r'^z[0-9a-f]{12}$', x.get('id') or '') for x in z['devices'])
          and len({x['id'] for x in z['devices']}) == len(z['devices']), 'the map ids: %r' % z['devices'])
    tm, so = byname.get('Teplomer') or {}, byname.get('Zasuvka chodba') or {}
    check(tm.get('parent_id') == so.get('id') and tm.get('parent_role') == 'router' and tm.get('link_lqi') == 77
          and tm.get('link') == 'parent', 'the thermometer\'s link: %r' % tm)
    check(re.match(r'^z[0-9a-f]{12}$', so.get('parent_id') or '') and so.get('parent_role') == 'coordinator'
          and so.get('link') == 'neighbour' and so.get('link_lqi') == 201, 'the socket\'s link: %r' % so)
    check((byname.get('Okno loznice') or {}).get('parent_id') is None, 'no scan, no link: %r' % byname.get('Okno loznice'))
    check(TEMP not in json.dumps(z) and ROUTER not in json.dumps(z), 'an address in the map: %r' % z)

    # (5.65) the Gateways window: a name, its health and the rest - never its address, MAC or host name
    code, gw = call('/api/notifier/topic/gateways', key=KEY)
    check(code == 200 and gw.get('ok') is True and gw.get('total') == 1, 'the gateways topic: %s %r' % (code, gw))
    g = (gw.get('gateways') or [{}])[0]
    check(g.get('name') == 'Hall gateway' and g.get('level') == 'warn' and g.get('why') == 'weak Wi-Fi' and g.get('online') is True
          and g.get('fw') == '1.3.4' and g.get('net') == 'wifi' and g.get('rssi') == -84 and g.get('heap_kb') == 175
          and g.get('radio') == 'running' and g.get('modules') == ['EFR32 radio'] and re.match(r'^g[0-9a-f]{12}$', g.get('id') or ''),
          'the gateway: %r' % g)
    raw = json.dumps(gw)
    check(not any(s in raw for s in ('192.0.2.44', 'e5:f6', 'zgw-hall', 'a1b2c3d4e5f6')), 'the gateway leaks: %s' % raw)
    code, out = call('/api/notifier/hello', key=KEY)
    check('gateways' in ((out.get('controls') or {}).get('topics') or []), 'hello names the gateways window: %r' % out.get('controls'))

    pw = got['power']
    check(pw['total'] == 1835.5 and pw['plugs'][0]['name'] == 'Zasuvka' and pw['plugs'][0]['w'] == 1835.5,
          'the power: %r' % pw)
    check(len(pw['hour']) == 3 and pw['hour'][-1][1] == 1835.5, 'the last hour: %r' % pw['hour'])

    h = got['heating']
    check({r['name'] for r in h['rooms']} == {'Obývák', 'Ložnice'} and h['enabled'] is True, 'the rooms: %r' % h)
    bed = next(r for r in h['rooms'] if r['name'] == 'Ložnice')
    check(bed['mode'] == 'comfort' and bed['temperature'] == 18.5 and isinstance(bed['target'], float), 'the bedroom: %r' % bed)

    print('roads')
    code, out = call('/api/notifier/topic/nope', key=KEY)
    check(code == 404, 'an unknown topic: %s %r' % (code, out))
    for road in ('/api/notifier/topic/', '/api/notifier/topic/Security', '/api/notifier/topic/a/b'):
        code, out = call(road, key=KEY)
        check(code in (400, 404), 'a malformed road %s: %s %r' % (road, code, out))
    code, out = call('/api/notifier/topic/ack', key=KEY)
    check(code == 405, 'GET of topic/ack: %s %r' % (code, out))
    code, out = call('/api/notifier/topic/security', {'x': 1}, key=KEY)
    check(code == 405, 'POST of a topic: %s %r' % (code, out))
    code, out = call('/api/notifier/topic/security', key='zmn_' + 'x' * 40)
    check(code == 401, 'a wrong key: %s' % code)

    print('kept for 2 s')
    built = []
    orig = d._ntf_topic_power
    d._ntf_topic_power = lambda: built.append(1) or orig()
    d.__dict__.get('_ntf_topic_kept', {}).pop('power', None)
    for _ in range(5):
        call('/api/notifier/topic/power', key=KEY)
    check(len(built) == 1, 'built %d times in a moment' % len(built))
    time.sleep(2.2)
    call('/api/notifier/topic/power', key=KEY)
    check(len(built) == 2, 'built again after 2 s: %d' % len(built))

    print('acknowledging')
    code, out = call('/api/notifier/topic/ack', {'id': alert_id}, key=KEY)
    check(code == 403 and len(d.active_alerts()) == 2, 'view alone does not acknowledge: %s %r' % (code, out))
    code, out = call('/api/notifier/keys', {'action': 'update', 'id': KID, 'topics': {'ack': True}}, S)
    check(code == 200 and d.notifier_topic_flags(d.notifier_key_by_id(KID)) == {'view': True, 'ack': True},
          'ack granted (and view with it): %s %r' % (code, out))
    code, out = call('/api/notifier/topic/security', key=KEY)
    check(out.get('can_ack') is True, 'can_ack now: %r' % out.get('can_ack'))
    for wrong in ({}, {'id': ''}, {'id': 'all'}, {'id': '../x'}, {'all': True}):
        code, out = call('/api/notifier/topic/ack', wrong, key=KEY)
        check(code == 400 and len(d.active_alerts()) == 2, 'a wrong acknowledgement %r: %s %r' % (wrong, code, out))
    code, out = call('/api/notifier/topic/ack', {'id': 'deadbeef'}, key=KEY)
    check(code == 404 and len(d.active_alerts()) == 2, 'an alert not standing: %s %r' % (code, out))
    code, out = call('/api/notifier/topic/ack', {'id': alert_id}, key=KEY)
    check(code == 200 and out.get('ok') and [a['id'] for a in d.active_alerts()] != [] and
          all(a['id'] != alert_id for a in d.active_alerts()) and len(d.active_alerts()) == 1,
          'acknowledged one: %s %r %r' % (code, out, d.active_alerts()))
    check(any("desktop app 'Office PC' acknowledged" in e for e in events()), 'the event names the app')
    code, out = call('/api/notifier/topic/security', key=KEY)
    check(len(out.get('alerts') or []) == 1, 'the window sees it gone at once: %r' % out.get('alerts'))

    print('taken away, switched off')
    call('/api/notifier/keys', {'action': 'update', 'id': KID, 'topics': {'view': False}}, S)
    code, out = call('/api/notifier/topic/heating', key=KEY)
    check(code == 403, 'taken away: %s' % code)
    call('/api/notifier/keys', {'action': 'update', 'id': KID, 'topics': {'view': True}}, S)
    call('/api/notifier/keys', {'action': 'disable'}, S)
    code, out = call('/api/notifier/topic/heating', key=KEY)
    check(code == 403 and out.get('off') is True, 'switched off: %s %r' % (code, out))

    print('the relay')
    php = (HERE / 'web' / 'index.php').read_text()
    check("'topic', 'topic-ack'" in php and "zigmon_relay('/api/notifier/topic/' . $name" in php
          and "['security', 'openings', 'batteries', 'zigbee', 'power', 'heating']" in php
          and "zigmon_relay('/api/notifier/topic/ack', 'POST'" in php, 'index.php relays do=topic and do=topic-ack')
    check(list(zigmon.Daemon.NOTIFIER_TOPICS) == ['security', 'openings', 'batteries', 'zigbee', 'power', 'heating'],
          'the topics the relay knows')
    # (5.65.1) the relay's own list of names let "gateways" through to nobody: every topic ZIGMon serves
    # must pass index.php's do=topic, or the window says "ZIGMon did not understand"
    import re as _re
    blk = php[php.index("if ($do === 'topic') {"):]
    blk = blk[:blk.index('zigmon_relay(')]
    let = set(_re.findall(r"'([a-z]+)'", blk.split('http_response_code')[0]))
    want = set(zigmon.Daemon.NOTIFIER_TOPICS) | set(zigmon.Daemon.NOTIFIER_MORE_TOPICS)
    check(want <= let, 'index.php turns away topics ZIGMon serves: %r' % sorted(want - let))
    check(not any('Traceback' in x for x in LOG), 'a traceback in the log')
finally:
    try:
        api.shutdown()
    except Exception:                                       # noqa: BLE001
        pass

print('FAILED %d' % len(bad) if bad else 'all good')
sys.exit(1 if bad else 0)
