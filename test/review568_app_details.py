#!/usr/bin/env python3
"""5.68: a device's details and its name from the desktop app (ZIGMon Notifier 1.8.0) - POST /api/notifier/topic/detail
and /topic/rename, each behind a permission of its own ("controls": details, configure), off on every key until an
administrator grants it.

  * a key's controls take details and configure (true or false, anything else refused); hello says them; granting
    either lets the key open the windows; the permissions' mark changes with them (the app sees it at once);
  * refused without them (403, nothing of the house in the answer); refused by GET (405);
  * details: a sensor by its id (only one this key may see), a device of the windows by its opaque "z..." id, a
    socket by its "p..." id - its name, room, model, battery, link, readings, last events, a day of its main reading;
    never an IP address, a MAC or a Zigbee id in the answer; an unknown id 404, one the key may not see 404;
  * the windows' rows carry the opaque id (batteries, offline, windows and doors);
  * rename: the alias only (Zigbee2MQTT's name stays), an empty name gives the device its own back, a socket is
    named in Plugs and sensors (409), a bad name 400, at most 10 a minute (429), written into the events with the
    app's name;
  * the PHP relay hands both roads on by POST.

    python3 test/review568_app_details.py < /dev/null

Port 22412. Every name, key and address here is made up.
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
W = Path(tempfile.mkdtemp(prefix='zigmon-details-'))
API_PORT = 22412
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


d = zigmon.Daemon()
d.notify = lambda *a, **k: None
d._ntf_setup()
PIR, TEMP, HIDDEN = '0x00158d0003000201', '0x00158d0003000202', '0x00158d0003000203'


def report(name, payload):
    d.handle_zigbee(name, json.dumps(payload).encode())


for ident, name, exposes in ((PIR, 'PIR Chodba', {'occupancy': {'access': 1, 'type': 'binary'}}),
                             (TEMP, 'Teplomer', {'temperature': {'access': 1, 'type': 'numeric', 'unit': '°C'}}),
                             (HIDDEN, 'Dvere sklep', {'contact': {'access': 1, 'type': 'binary'}})):
    d.store.upsert_device({'id': ident, 'name': name, 'source': 'zigbee', 'kind': 'EndDevice', 'exposes': exposes,
                           'model': 'RTCGQ11LM', 'vendor': 'Aqara'})
    d.names[name] = ident
report('PIR Chodba', {'occupancy': False, 'battery': 23, 'linkquality': 72})
report('Teplomer', {'temperature': 21.5, 'battery': 12, 'linkquality': 40})
report('Dvere sklep', {'contact': True, 'battery': 80, 'linkquality': 90})
d.store.add_event('device', 'PIR Chodba: battery low (from 192.168.1.50)', 'warn', PIR)
d.store.set_meta('managed', json.dumps({'plugs': [
    {'name': 'Zasuvka', 'host': '127.0.0.1:2', 'switch_id': 0, 'kind': 'plug', 'host_state': 'enabled'}], 'sensors': []}))
d.reload_devices()
for p in d.plugs.values():
    p.error = None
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


def leaks(out):
    text = json.dumps({k: v for k, v in out.items() if k != 'id'}, ensure_ascii=False)   # the id the app asked with, echoed
    return [p.pattern for p in LEAKS if p.search(text)]


try:
    d.account_add('owner', 'admin', 'owner pass 12', must_change=False, quiet=True)
    S = call('/api/auth/login', {'name': 'owner', 'password': 'owner pass 12'})[1].get('token') or ''
    call('/api/notifier/keys', {'action': 'enable'}, S)
    code, out = call('/api/notifier/keys', {'action': 'create', 'name': 'Office PC', 'devices': [PIR]}, S)
    KEY, KID = out.get('key') or '', out.get('id') or ''
    check(code == 200 and KEY.startswith('zmn_'), 'the key made: %s %r' % (code, out))
    zref = d.notifier_dev_id(TEMP)
    pref = d.notifier_plug_id('Zasuvka')

    print('off until granted')
    code, out = call('/api/notifier/hello', key=KEY)
    check(out.get('controls', {}).get('details') is False and out['controls'].get('configure') is False, 'hello: %r' % out.get('controls'))
    mark0 = d.notifier_perm_mark(d.notifier_key_by_id(KID))
    for road, body in (('detail', {'id': PIR}), ('rename', {'id': PIR, 'name': 'X'})):
        code, out = call('/api/notifier/topic/' + road, body, key=KEY)
        check(code == 403 and out.get('allowed') is False and set(out) <= {'ok', 'allowed', 'error'}, '%s before: %s %r' % (road, code, out))
        code, out = call('/api/notifier/topic/' + road, key=KEY)
        check(code == 405, '%s by GET: %s %r' % (road, code, out))
    for wrong in ({'details': 'yes'}, {'details': 1}, {'configure': None, 'switch': 'x'}):
        code, out = call('/api/notifier/keys', {'action': 'update', 'id': KID, 'controls': wrong}, S)
        check(code == 400, 'controls %r: %s %r' % (wrong, code, out))

    print('details granted')
    code, out = call('/api/notifier/keys', {'action': 'update', 'id': KID, 'controls': {'details': True}}, S)
    check(code == 200, 'granted: %s %r' % (code, out))
    key = d.notifier_key_by_id(KID)
    check(d.notifier_perm_mark(key) != mark0, 'the permissions\' mark did not change')
    check(d.notifier_topic_flags(key)['view'] is True, 'details do not open the windows')
    code, out = call('/api/notifier/hello', key=KEY)
    check(out['controls'].get('details') is True and out['controls'].get('configure') is False, 'hello: %r' % out.get('controls'))
    code, out = call('/api/notifier/topic/detail', {'id': PIR}, key=KEY)
    check(code == 200 and out.get('name') == 'PIR Chodba' and out.get('battery') == 23 and out.get('linkquality') == 72
          and out.get('model') == 'RTCGQ11LM' and out.get('can_rename') is False and out.get('headline') in (None, '') or isinstance(out.get('headline'), str), 'the sensor: %s %r' % (code, str(out)[:400]))
    check(any(r['label'] and r['value'] for r in out.get('readings') or []), 'no readings: %r' % out.get('readings'))
    check(any('battery low' in e['text'] for e in out.get('events') or []), 'no events: %r' % out.get('events'))
    check(not leaks(out), 'an address in the details: %r %s' % (leaks(out), json.dumps(out)[:400]))
    code, out = call('/api/notifier/topic/detail', {'id': zref}, key=KEY)
    check(code == 200 and out.get('name') == 'Teplomer' and out.get('id') == zref and not leaks(out), 'by its opaque id: %s %r' % (code, str(out)[:300]))
    code, out = call('/api/notifier/topic/detail', {'id': pref}, key=KEY)
    check(code == 200 and out.get('can_rename') is False, 'the socket: %s %r' % (code, str(out)[:300]))
    code, out = call('/api/notifier/topic/detail', {'id': HIDDEN}, key=KEY)
    check(code == 404, 'a sensor the key may not see: %s %r' % (code, out))
    for wrong in ({'id': 'z000000000000'}, {'id': 'x' * 300}, {'id': ''}, {}):
        code, out = call('/api/notifier/topic/detail', wrong, key=KEY)
        check(code == 404, 'an unknown id %r: %s %r' % (wrong, code, out))
    code, out = call('/api/notifier/topic/rename', {'id': PIR, 'name': 'X'}, key=KEY)
    check(code == 403, 'renamed with details only: %s %r' % (code, out))

    print('the windows\' rows carry the opaque id')
    code, out = call('/api/notifier/topic/batteries', key=KEY)
    check(any(r.get('ref') == zref for r in out.get('devices') or []), 'batteries: %r' % out.get('devices'))
    code, out = call('/api/notifier/topic/openings', key=KEY)
    check(any(r.get('ref') == d.notifier_dev_id(HIDDEN) for r in out.get('sensors') or []), 'openings: %r' % out.get('sensors'))

    print('rename granted')
    code, out = call('/api/notifier/keys', {'action': 'update', 'id': KID, 'controls': {'configure': True, 'details': True}}, S)
    check(code == 200, 'granted: %s %r' % (code, out))
    code, out = call('/api/notifier/topic/detail', {'id': PIR}, key=KEY)
    check(out.get('can_rename') is True, 'can_rename: %r' % out.get('can_rename'))
    code, out = call('/api/notifier/topic/rename', {'id': PIR, 'name': 'Chodba pohyb'}, key=KEY)
    check(code == 200 and out.get('name') == 'Chodba pohyb', 'renamed: %s %r' % (code, out))
    dev = d.store.device(PIR)
    check(dev.get('alias') == 'Chodba pohyb' and dev.get('name') == 'PIR Chodba', 'the alias only: %r' % dev)
    check(any("desktop app 'Office PC'" in e and 'Chodba pohyb' in e for e in events()), 'the event: %r' % events()[-3:])
    code, out = call('/api/notifier/sensors', key=KEY)
    check(any(s.get('name') == 'Chodba pohyb' for s in out.get('sensors') or []), 'the sensors list: %r' % out.get('sensors'))
    code, out = call('/api/notifier/topic/rename', {'id': PIR, 'name': ''}, key=KEY)
    check(code == 200 and out.get('name') == 'PIR Chodba' and not d.store.device(PIR).get('alias'), 'its own back: %s %r' % (code, out))
    code, out = call('/api/notifier/topic/rename', {'id': pref, 'name': 'Lednice'}, key=KEY)
    check(code == 409, 'a socket renamed: %s %r' % (code, out))
    for wrong in ({'id': PIR, 'name': 'a<b>'}, {'id': PIR, 'name': 'x' * 61}, {'id': PIR, 'name': 5}):
        code, out = call('/api/notifier/topic/rename', wrong, key=KEY)
        check(code == 400, 'a bad name %r: %s %r' % (wrong, code, out))
    code, out = call('/api/notifier/topic/rename', {'id': HIDDEN, 'name': 'Y'}, key=KEY)
    check(code == 404 and d.store.device(HIDDEN).get('alias') in (None, ''), 'a sensor the key may not see renamed: %s %r' % (code, out))
    seen = [call('/api/notifier/topic/rename', {'id': zref, 'name': 'T%d' % i}, key=KEY)[0] for i in range(12)]
    check(429 in seen and seen.count(200) <= 8, 'no limit: %r' % seen)

    print('taken away: refused again at once')
    call('/api/notifier/keys', {'action': 'update', 'id': KID, 'controls': {}}, S)
    code, out = call('/api/notifier/topic/detail', {'id': PIR}, key=KEY)
    check(code == 403, 'details after: %s %r' % (code, out))

    print('the PHP relay')
    php = (HERE / 'web' / 'index.php').read_text()
    check("'topic-detail' => 'detail'" in php and "'topic-rename' => 'rename'" in php
          and "$do === 'topic-detail' || $do === 'topic-rename'" in php, 'the relay does not hand them on')
    check("controls.details" in php and "controls.configure" in php and "'controls-details'" in php, 'the key dialog has no cards')
finally:
    api.stop() if hasattr(api, 'stop') else None

print()
print('review568_app_details: %s' % ('all passed' if not bad else '%d failed' % len(bad)))
import os                                                   # noqa: E402
os._exit(1 if bad else 0)
