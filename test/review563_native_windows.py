#!/usr/bin/env python3
"""The tray's at-a-glance rows open native windows of the desktop app (ZIGMon Notifier), never the browser - and what
the app may do from them:

  * two topics only the app asks for: offline (every device offline or gone quiet - as the tray's overview counts
    them - with its room, how long it has been gone, when it was last heard, through what, of what kind) and alerts
    (the standing alerts and the security alerts of the Wi-Fi sniffers and the intrusion detection - their severity,
    the gateway, the SSID and the channel of an evil twin, never the access point's address - and a timeline);
  * House power says each socket's opaque id, whether ZIGMon switches it, whether a hand took it over, today's cost;
    Batteries the model;
  * a key's "controls" block - switch (every socket, or the ones listed) and hush - off on every key until an
    administrator grants it (an operator cannot); hello says it; granting either opens the windows too;
  * POST topic/switch: 403 without controls.switch and for a socket not listed, 404 for one not there, 409 for one
    only measured, 400 for a malformed ask, 429 past the rate; done as a Stream Deck's press is - a hand's command,
    the socket's timer called off by "off", "by hand" taking it over - and written into the events with the app's
    name;
  * POST topic/hush: 403 without controls.hush; minutes / until / off - quiet_until, for everyone, as the deck's
    "alerts_mute";
  * no IP address, MAC, Zigbee id or phone number in any answer; GET of the POST roads 405; the relay knows them.

    python3 test/review563_native_windows.py < /dev/null

Port 21985. Every name, key and address here is made up.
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
W = Path(tempfile.mkdtemp(prefix='zigmon-native-'))
API_PORT = 21985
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
    'heating_enforce': 'never', 'price_per_kwh': 6.5, 'currency': 'Kč'})

d = zigmon.Daemon()
d.notify = lambda *a, **k: None
d.heating_apply = lambda *a, **k: None
d._ntf_setup()

LIVING, BED = 'r1', 'r2'
BULB, TEMP, ROUTER = '0x00158d0003000201', '0x00158d0003000202', '0x00158d0003000203'


def report(name, payload):
    d.handle_zigbee(name, json.dumps(payload).encode())


for ident, name, kind, exposes in (
        (BULB, 'Zarovka', 'EndDevice', {'state': {'access': 7, 'type': 'binary'}}),
        (TEMP, 'Teplomer', 'EndDevice', {'temperature': {'access': 1, 'type': 'numeric', 'unit': '°C'}}),
        (ROUTER, 'Zasuvka chodba', 'Router', {'state': {'access': 7, 'type': 'binary'}})):
    d.store.upsert_device({'id': ident, 'name': name, 'source': 'zigbee', 'kind': kind, 'exposes': exposes,
                           'vendor': 'IKEA', 'model': 'TRADFRI 10.0.0.7'})
    d.names[name] = ident
report('Zarovka', {'state': 'ON', 'linkquality': 120})
report('Teplomer', {'temperature': 18.5, 'battery': 12, 'linkquality': 40})
report('Zasuvka chodba', {'state': 'ON', 'linkquality': 200})
d.set_availability(BULB, 'online', 'Zarovka')
d.set_availability(BULB, 'offline', 'Zarovka')
d.store.set_meta('rooms', json.dumps([{'id': LIVING, 'name': 'Obývák'}, {'id': BED, 'name': 'Ložnice'}]))
d.store.set_meta('room_of', json.dumps({BULB: LIVING, TEMP: BED, 'Lampa': LIVING}))
d.store.set_meta('managed', json.dumps({'plugs': [
    {'name': 'Lampa', 'host': '127.0.0.1:1', 'switch_id': 0, 'kind': 'plug', 'role': 'light', 'host_state': 'enabled'},
    {'name': 'Zasuvka', 'host': '127.0.0.1:2', 'switch_id': 0, 'kind': 'plug', 'host_state': 'enabled'},
    {'name': 'Elektromer', 'host': '127.0.0.1:3', 'switch_id': 0, 'kind': 'plug', 'host_state': 'enabled',
     'monitor_only': True}], 'sensors': []}))
d.reload_devices()
for nm, out, w in (('Lampa', False, 0.0), ('Zasuvka', True, 1835.5), ('Elektromer', True, 12.0)):
    d.plugs[nm].flat = {'switch.output': out, 'switch.apower': w}
    d.plugs[nm].output = out
    d.plugs[nm].error = None
    d.live['plug:' + nm] = {'payload': {'switch.apower': w}, 'ts': time.time()}
d.raise_alert('Suricata: a port scan from 203.0.113.77 against aa:bb:cc:dd:ee:ff (evil.example.com)')
d.raise_alert('Wi-Fi (Hall): evil twin of "Domov" from AA:BB:CC:DD:EE:01 on channel 6', kind='evil_twin')
d.sec_alert_open('wifi', 'evil_twin', 'high', 'ESP32 gateway Hall, Wi-Fi: evil twin of "Domov" from AA:BB:CC:DD:EE:01 on channel 6')
d.sec_alert_open('wifi', 'deauth_flood', 'medium', 'ESP32 gateway Garaz, Wi-Fi: deauth flood against 192.168.1.20 on channel 11')
d.store.add_event('security', 'ESP32 gateway Hall, Wi-Fi: evil twin of "Domov" from AA:BB:CC:DD:EE:01 on channel 6',
                  'crit', 'esp:c0ffee')
d.store.add_event('security', 'Suricata IDS: 12 alerts from 198.51.100.9 - call +420 777 123 456', 'warn')
d.store.flush(10)

FIRED, HANDS = [], []
d._fire_target = lambda target, do, origin, *a, **k: FIRED.append((target[0], getattr(target[1], 'name', target[1]), do, origin))
_manual = d.manual_command
d.manual_command = lambda target, do, by, was_on=None: HANDS.append((target[1].name, do, by, was_on)) or _manual(target, do, by, was_on)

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


def quiet_until():
    return float(d.store.get_meta('quiet_until') or 0)


LEAKS = [re.compile(p) for p in (r'\b\d{1,3}(?:\.\d{1,3}){3}\b', r'(?i)\b(?:[0-9a-f]{2}:){5}[0-9a-f]{2}\b',
                                   r'0x00158d', r'777 ?123 ?456', r'example\.com', r'127\.0\.0\.1')]


def no_leak(what, out):
    raw = json.dumps(out, ensure_ascii=False)
    for rx in LEAKS:
        check(not rx.search(raw), '%s leaks %s: %s' % (what, rx.pattern, rx.search(raw)))


try:
    d.account_add('owner', 'admin', 'owner pass 12', must_change=False, quiet=True)
    d.account_add('jana', 'operator', 'jana pass 12', must_change=False, quiet=True)
    S = call('/api/auth/login', {'name': 'owner', 'password': 'owner pass 12'})[1].get('token') or ''
    SO = call('/api/auth/login', {'name': 'jana', 'password': 'jana pass 12'})[1].get('token') or ''
    check(S and SO, 'the sign-ins')
    call('/api/notifier/keys', {'action': 'enable'}, S)
    code, out = call('/api/notifier/keys', {'action': 'create', 'name': 'Office PC'}, S)
    KEY, KID = out.get('key') or '', out.get('id') or ''
    check(code == 200 and KEY.startswith('zmn_'), 'the key made: %s %r' % (code, out))

    print('off until granted')
    row = next((r for r in d.notifier_keys() if r['id'] == KID), {})
    check('controls' not in row, 'a new key carries a controls block: %r' % row.get('controls'))
    code, out = call('/api/notifier/hello', key=KEY)
    check(out.get('controls') == {'switch': False, 'hush': False, 'details': False, 'configure': False,      # (5.68) details, rename
                                  'topics': ['offline', 'alerts', 'gateways', 'energy', 'smoke']},              # (5.67) energy, (5.79) smoke
          'hello before: %r' % out.get('controls'))
    check(out.get('topics', {}).get('view') is False, 'the windows before: %r' % out.get('topics'))
    for t in ('offline', 'alerts'):
        code, out = call('/api/notifier/topic/' + t, key=KEY)
        check(code == 403 and set(out) <= {'ok', 'allowed', 'error'} and 'Topic windows' in out.get('error', ''),
              '%s before: %s %r' % (t, code, out))
    pid_lampa, pid_zas, pid_meter = (d.notifier_plug_id(n) for n in ('Lampa', 'Zasuvka', 'Elektromer'))
    code, out = call('/api/notifier/topic/switch', {'id': pid_lampa, 'on': True}, key=KEY)
    check(code == 403 and 'Switch from the app' in out.get('error', '') and not FIRED, 'a switch before: %s %r' % (code, out))
    code, out = call('/api/notifier/topic/hush', {'minutes': 60}, key=KEY)
    check(code == 403 and 'Hush alerts' in out.get('error', '') and quiet_until() < time.time(), 'a hush before: %s %r' % (code, out))
    code, out = call('/api/notifier/keys', {'action': 'update', 'id': KID, 'controls': {'switch': True}}, SO)
    check(code == 403 and not d.notifier_control_flags(d.notifier_key_by_id(KID))['switch'], 'granted by an operator: %s' % code)
    for wrong in ({'switch': 'yes'}, {'look': True}, ['switch'], {'plugs': 'all'}, {'plugs': ['../x']}):
        code, out = call('/api/notifier/keys', {'action': 'update', 'id': KID, 'controls': wrong}, S)
        check(code == 400, 'a controls block that is none %r: %s %r' % (wrong, code, out))
    code, out = call('/api/notifier/keys', session=S)
    check('controls' not in next(x for x in out['keys'] if x['id'] == KID), 'the keys view says controls before')
    cands = {x['name']: x for x in out.get('switch_devices') or []}
    check(set(cands) == {'Lampa', 'Zasuvka'} and cands['Lampa']['id'] == pid_lampa and cands['Lampa']['kind'] == 'light'
          and cands['Lampa']['room'] == 'Obývák', 'the sockets a key may be given (not the measured one): %r' % cands)

    print('the windows only (view)')
    call('/api/notifier/keys', {'action': 'update', 'id': KID, 'topics': {'view': True}}, S)
    code, off = call('/api/notifier/topic/offline', key=KEY)
    check(code == 200 and off.get('topic') == 'offline' and isinstance(off.get('at'), int), 'offline: %s %r' % (code, off))
    no_leak('offline', off)
    zr = next((x for x in off.get('devices') or [] if x['name'] == 'Zarovka'), None)
    check(zr is not None and zr['kind'] == 'zigbee' and zr['room'] == 'Obývák' and isinstance(zr['last_seen'], int)
          and isinstance(zr['offline_at'], int) and zr['model'] == 'IKEA TRADFRI …', 'the bulb offline: %r' % zr)
    ov = d.notifier_overview()['offline']
    check(off['count'] == ov['count'] and {x['name'] for x in off['devices']} >= {x['name'] for x in ov['devices']},
          'the same devices as the tray counts: %r %r' % (off['count'], ov))
    check(off['total'] >= off['count'] >= 1 and all(x['name'] != 'Teplomer' for x in off['devices']), 'online ones left out')

    code, al = call('/api/notifier/topic/alerts', key=KEY)
    check(code == 200 and al.get('topic') == 'alerts', 'alerts: %s %r' % (code, str(al)[:200]))
    no_leak('alerts', al)
    check([a['text'][:5] for a in al['standing']] == ['Wi-Fi', 'Suric'], 'standing, newest first: %r' % al['standing'])
    tw = al['standing'][0]
    check(tw['kind'] == 'evil_twin' and tw['gateway'] == 'Hall' and tw['ssid'] == 'Domov' and tw['channel'] == 6
          and tw['link'] == '#alerts/' + tw['id'], 'the standing evil twin: %r' % tw)
    sec = al['security']
    check(len(sec) == 2 and sec[0]['kind'] == 'deauth_flood' and sec[1]['severity'] == 'high' and sec[1]['gateway'] == 'Hall'
          and sec[1]['ssid'] == 'Domov' and sec[1]['channel'] == 6 and sec[0]['channel'] == 11 and sec[0]['gateway'] == 'Garaz'
          and sec[1]['source'] == 'sniffer' and sec[1]['link'] == '#alerts/' + sec[1]['id'], 'the security alerts: %r' % sec)
    check('…' in sec[1]['text'] and 'evil twin' in sec[1]['text'], 'the access point masked: %r' % sec[1]['text'])
    check({e['source'] for e in al['timeline']} >= {'sniffer', 'suricata'}, 'the timeline: %r' % al['timeline'])
    check(al['can_ack'] is False and al['can_hush'] is False and al['muted_until'] is None and al['count'] == 4,
          'what this key may do: %r' % {k: al.get(k) for k in ('can_ack', 'can_hush', 'muted_until', 'count')})

    code, pw = call('/api/notifier/topic/power', key=KEY)
    no_leak('power', pw)
    byname = {p['name']: p for p in pw['plugs']}
    check(byname['Lampa']['id'] == pid_lampa and byname['Lampa']['switchable'] is True and byname['Elektromer']['switchable'] is False
          and all(p['can_switch'] is False for p in pw['plugs']) and pw['can_switch'] is False and byname['Lampa']['held'] is None,
          'the sockets: %r' % pw['plugs'])
    check(pw['price_per_kwh'] == 6.5 and pw['currency'] == 'Kč' and 'cost_today' in pw and pw['spot'] is None,
          'the money: %r' % {k: pw.get(k) for k in ('price_per_kwh', 'currency', 'cost_today', 'spot')})
    code, bt = call('/api/notifier/topic/batteries', key=KEY)
    check(bt['devices'] and bt['devices'][0]['model'] == 'IKEA TRADFRI …', 'the battery\'s model (no address): %r' % bt['devices'][:1])

    print('switch from the app')
    code, out = call('/api/notifier/keys', {'action': 'update', 'id': KID, 'topics': {'view': False},
                                            'controls': {'switch': True, 'plugs': [pid_lampa, pid_meter, 'p000000000000']}}, S)
    check(code == 200, 'granted: %s %r' % (code, out))
    f = d.notifier_control_flags(d.notifier_key_by_id(KID))
    check(f == {'switch': True, 'hush': False, 'details': False, 'configure': False, 'plugs': [pid_lampa]},
          'only real, switchable sockets kept: %r' % f)
    check(d.notifier_topic_flags(d.notifier_key_by_id(KID))['view'] is True, 'switching opens the windows too')
    check(any('switch from the app (1)' in e for e in events()), 'the event says so: %r' % events()[-1:])
    code, out = call('/api/notifier/hello', key=KEY)
    check(out['controls']['switch'] is True and out['topics']['view'] is True, 'hello now: %r' % out['controls'])
    code, out = call('/api/notifier/keys', session=S)
    check(next(x for x in out['keys'] if x['id'] == KID).get('controls') == f, 'the keys view once granted')
    code, pw = call('/api/notifier/topic/power', key=KEY)
    byname = {p['name']: p for p in pw['plugs']}
    check(pw['can_switch'] is True and byname['Lampa']['can_switch'] is True and byname['Zasuvka']['can_switch'] is False
          and byname['Elektromer']['can_switch'] is False, 'per socket: %r' % pw['plugs'])
    code, out = call('/api/notifier/topic/switch', {'id': pid_zas, 'on': False}, key=KEY)
    check(code == 403 and out.get('allowed') is False and not FIRED, 'one not listed: %s %r' % (code, out))
    for wrong in ({}, {'id': pid_lampa}, {'id': pid_lampa, 'on': 'yes'}, {'id': 'Lampa', 'on': True},
                  {'id': pid_lampa, 'on': True, 'by_hand': 1}):
        code, out = call('/api/notifier/topic/switch', wrong, key=KEY)
        check(code == 400 and not FIRED, 'a malformed switch %r: %s %r' % (wrong, code, out))
    code, out = call('/api/notifier/topic/switch', {'id': 'p0123456789ab', 'on': True}, key=KEY)
    check(code == 404, 'one not there: %s %r' % (code, out))
    code, out = call('/api/notifier/topic/switch', {'id': pid_lampa, 'on': True}, key=KEY)
    check(code == 200 and out.get('ok') and out.get('id') == pid_lampa, 'switched on: %s %r' % (code, out))
    check(FIRED == [('plug', 'Lampa', 'on', "desktop app 'Office PC'")], 'fired as a hand does: %r' % FIRED)
    check(HANDS and HANDS[-1][:3] == ('Lampa', 'on', "desktop app 'Office PC'") and HANDS[-1][3] is False,
          'a hand\'s command, with how it was: %r' % HANDS)
    check(any("desktop app 'Office PC' switched Lampa on" in e for e in events()), 'the event: %r' % events()[-2:])
    check(d.target_held('Lampa') is None, 'not taken over without "by hand"')
    # by hand: taken over from the rules, as a deck's press with "By hand"
    code, out = call('/api/notifier/topic/switch', {'id': pid_lampa, 'on': True, 'by_hand': True}, key=KEY)
    for _ in range(50):
        if d.target_held('Lampa'):
            break
        time.sleep(0.05)
    held = d.target_held('Lampa')
    check(code == 200 and held and held.get('by') == "desktop app 'Office PC'", 'taken over by hand: %s %r' % (code, held))
    code, pw = call('/api/notifier/topic/power', key=KEY)
    hp = next(p for p in pw['plugs'] if p['name'] == 'Lampa')
    check(hp['held'] and "desktop app 'Office PC'" in hp['held']['by'] and isinstance(hp['held']['until'], int),
          'the window sees it held (no stale copy): %r' % hp['held'])
    # off: the socket's timer called off, as a deck's off does; by hand: given back
    with d._for_lock:
        d._for_backs[d._for_key(('plug', d.plugs['Lampa']))] = {'due': time.time() + 600, 'target': ('plug', d.plugs['Lampa']),
                                                                'back': 'off', 'origin': 'test', 'span': 600, 'honour': False}
    time.sleep(0.3)
    code, out = call('/api/notifier/topic/switch', {'id': pid_lampa, 'on': False, 'by_hand': True}, key=KEY)
    for _ in range(50):
        if not d.target_held('Lampa'):
            break
        time.sleep(0.05)
    check(code == 200 and d._for_key(('plug', d.plugs['Lampa'])) not in d._for_backs, 'off calls the timer off: %s %r' % (code, out))
    check(d.target_held('Lampa') is None, 'given back to the rules by an off by hand')
    # every socket (none listed); a measured one is never switched; an offline one says so
    call('/api/notifier/keys', {'action': 'update', 'id': KID, 'controls': {'switch': True}}, S)
    n = len(FIRED)
    code, out = call('/api/notifier/topic/switch', {'id': pid_meter, 'on': False}, key=KEY)
    check(code in (403, 409) and len(FIRED) == n, 'a measured one: %s %r' % (code, out))
    d.plugs['Zasuvka'].error = 'timed out'
    code, out = call('/api/notifier/topic/switch', {'id': pid_zas, 'on': False}, key=KEY)
    check(code == 409 and 'does not answer' in out.get('error', '') and len(FIRED) == n, 'an offline one: %s %r' % (code, out))
    d.plugs['Zasuvka'].error = None
    d._ntf_switch_rates = {}
    d.NOTIFIER_SWITCH_RATE_MIN = 4               # (each answer waits a moment for the socket: the minute's cap is tried)
    codes = [call('/api/notifier/topic/switch', {'id': pid_zas, 'on': True}, key=KEY)[0] for _ in range(6)]
    check(codes[:4] == [200] * 4 and codes[4:] == [429, 429], 'past the rate: %r' % codes)
    d.NOTIFIER_SWITCH_RATE_MIN = zigmon.Daemon.NOTIFIER_SWITCH_RATE_MIN

    print('hush')
    code, out = call('/api/notifier/topic/hush', {'minutes': 60}, key=KEY)
    check(code == 403 and quiet_until() < time.time(), 'switch alone does not hush: %s' % code)
    call('/api/notifier/keys', {'action': 'update', 'id': KID, 'controls': {'switch': True, 'hush': True}}, S)
    for wrong in ({}, {'minutes': 0}, {'minutes': 2000}, {'minutes': '60'}, {'minutes': True}, {'until': 1},
                  {'until': time.time() + 3 * 86400}):
        code, out = call('/api/notifier/topic/hush', wrong, key=KEY)
        check(code == 400 and quiet_until() < time.time(), 'a malformed hush %r: %s %r' % (wrong, code, out))
    code, out = call('/api/notifier/topic/hush', {'minutes': 60}, key=KEY)
    check(code == 200 and isinstance(out.get('muted_until'), int) and abs(out['muted_until'] - (time.time() + 3600)) < 10
          and abs(quiet_until() - (time.time() + 3600)) < 10, 'hushed an hour: %s %r' % (code, out))
    check(d.alerts_hushed() and any("desktop app 'Office PC'" in e and 'hushed' in e for e in events()), 'hushed, with the event')
    code, al = call('/api/notifier/topic/alerts', key=KEY)
    check(al.get('can_hush') is True and isinstance(al.get('muted_until'), int), 'the alerts window sees it: %r' % al.get('muted_until'))
    until = int(time.time()) + 2 * 3600
    code, out = call('/api/notifier/topic/hush', {'until': until}, key=KEY)
    check(code == 200 and abs(quiet_until() - until) < 70, 'until a time: %s %r' % (code, out))
    code, out = call('/api/notifier/topic/hush', {'off': True}, key=KEY)
    check(code == 200 and out.get('muted_until') is None and not d.alerts_hushed(), 'heard again: %s %r' % (code, out))

    print('roads')
    for road in ('switch', 'hush'):
        code, out = call('/api/notifier/topic/' + road, key=KEY)
        check(code == 405, 'GET of topic/%s: %s %r' % (road, code, out))
    code, out = call('/api/notifier/topic/offline', {'x': 1}, key=KEY)
    check(code == 405, 'POST of a topic: %s %r' % (code, out))
    code, out = call('/api/notifier/topic/switch', {'id': pid_lampa, 'on': True}, key='zmn_' + 'x' * 40)
    check(code == 401, 'a wrong key: %s' % code)
    call('/api/notifier/keys', {'action': 'update', 'id': KID, 'controls': None}, S)
    code, out = call('/api/notifier/topic/switch', {'id': pid_lampa, 'on': True}, key=KEY)
    check(code == 403, 'taken away: %s' % code)
    check(d.notifier_topic_flags(d.notifier_key_by_id(KID))['view'] is False, 'and the windows with it (view was off)')
    call('/api/notifier/keys', {'action': 'update', 'id': KID, 'controls': {'hush': True}}, S)
    call('/api/notifier/keys', {'action': 'disable'}, S)
    code, out = call('/api/notifier/topic/hush', {'minutes': 30}, key=KEY)
    check(code == 403 and out.get('off') is True and not d.alerts_hushed(), 'switched off: %s %r' % (code, out))

    print('the relay')
    php = (HERE / 'web' / 'index.php').read_text()
    check("'topic-switch'" in php and "'topic-hush'" in php and "['offline', 'alerts', 'gateways', 'energy', 'smoke']" in php
          and "zigmon_relay('/api/notifier/topic/' . $road, 'POST'" in php, 'index.php relays the new roads')
    check('Switch from the app' in php and 'Hush alerts' in php and 'switch_devices' in php, 'the key dialog offers them')
    check(not any('Traceback' in x for x in LOG), 'a traceback in the log: %r' % [x for x in LOG if 'Traceback' in x][:1])
finally:
    try:
        api.shutdown()
    except Exception:                                       # noqa: BLE001
        pass

print('FAILED %d' % len(bad) if bad else 'all good')
sys.exit(1 if bad else 0)
