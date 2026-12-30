#!/usr/bin/env python3
"""A lock switched off on its ESP32 gateway's own page (esp32 PROTOCOL.md 5.4), ZIGMon's side, against test/mockesp.py.

The gateway stops describing the lock (its id only, under its module's "off"), has no state for it and answers a command
to it 404, and says "removed"; switched on again it is described as before and says "added". ZIGMon:
  * follows at once (the events), keeps the lock as gone - switched off, not lost: no availability event, no alert, no
    "gone" warning on the gateway's card, not among the offline devices; Detect lists it under "No longer on <gateway>"
    marked switched off (and offers no re-attach for it); what was chosen for it (used) is kept;
  * switched on again: the same device (the same id, its history), used as before, online without an "online" alert,
    commands go to it again.

    python3 test/esp_lock_switch.py < /dev/null

Ports 20765 (the API) and 20766 (the fake gateway). Every name and number here is made up.
"""
import json
import socket
import sys
import tempfile
import time
import urllib.error
import urllib.request
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(HERE / 'test'))
W = Path(tempfile.mkdtemp(prefix='zigmon-esplocksw-'))
API_PORT, GW_PORT = 20765, 20766
bad = []


def check(ok, what):
    print(('ok   ' if ok else 'FAIL ') + what)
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


def port_free(port):
    for _ in range(60):
        s = socket.socket()
        try:
            s.bind(('127.0.0.1', port))
            return True
        except OSError:
            time.sleep(2)
        finally:
            s.close()
    return False


for p in (API_PORT, GW_PORT):
    if not port_free(p):
        print('port %d stays busy' % p)
        sys.exit(2)

sys.argv = ['zigmon']
sys.path.insert(0, str(HERE))
import zigmon                                               # noqa: E402
import mockesp                                              # noqa: E402

zigmon.log = lambda *a, **k: None
zigmon.load_config()
(W / 'state').mkdir()
zigmon.CONFIG.update({
    'db_file': str(W / 'z.db'), 'api_port': API_PORT, 'api_host': '127.0.0.1', 'token_file': str(W / 'token'),
    'pin': '', 'sensors': [], 'plugs': [], 'mqtt_host': '', 'log_file': '', 'state_dir': str(W / 'state'),
    'debug': 0, 'blacklist': 0, 'public_view': False, 'deck_dir': str(W / 'nodeck'), 'heating_enforce': 'never'})
d = zigmon.Daemon()
NOTES = []
d.notify = lambda msg, *a, **k: NOTES.append(msg)
d.notify_channels = lambda: ['ntfy']                         # as a house that has a road for its alerts
d.ESP_WAIT_S = 1
d.ESP_BACKOFF_S = (0.2, 0.5)
d.ESP_HELLO_S = 2
gw = mockesp.FakeGateway(GW_PORT).start()
GWID = mockesp.GW_ID
for e in gw.entities:                                        # what each lock is, whatever it is called (PROTOCOL.md 5.3)
    if e['id'] == 'yeelock.cabinet':
        e['uid'] = 'sn:TESTCAB01'
CAB = 'esp:%s:yeelock.cabinet' % GWID
FRONT = 'esp:%s:yeelock.front' % GWID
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


def events(kind=None, device=None):
    d.store.flush(10)
    q, a = 'SELECT kind, level, detail, device FROM events WHERE 1=1', []
    if kind:
        q += ' AND kind=?'
        a.append(kind)
    if device:
        q += ' AND device=?'
        a.append(device)
    with d.store.lock:
        return d.store.db.execute(q + ' ORDER BY id', a).fetchall()


def devs():
    with d.store.lock:
        return sorted(r[0] for r in d.store.db.execute("SELECT id FROM devices WHERE id LIKE ? AND removed=0",
                                                       ('esp:%s:%%' % GWID,)).fetchall())


try:
    d.account_add('owner', 'admin', 'owner pass 12', must_change=False, quiet=True)
    S = call('/api/auth/login', {'name': 'owner', 'password': 'owner pass 12'})[1].get('token') or ''
    code, out = call('/api/esp', {'action': 'pair', 'address': '127.0.0.1:%d' % GW_PORT, 'code': gw.new_code(),
                                  'fingerprint': gw.fingerprint, 'confirmed': True, 'name': 'Hall'}, S)
    check(code == 200, 'paired: %s %r' % (code, out))
    code, out = call('/api/esp', {'action': 'detect', 'id': GWID}, S)
    check(code == 200 and d.store.device(CAB) is not None, 'detected, the cabinet a device: %s' % code)
    check(until(lambda: ((d.live.get(CAB) or {}).get('payload') or {}).get('battery') == 41, 8), 'its state into the house')
    d.store.store_sample(CAB, int(time.time()) - 600, {'battery': 40})
    d.store.flush(10)
    devs_before = devs()
    ev0 = len(events())

    print('switched off on the gateway')
    gw.lock_switch('yeelock.cabinet', False)
    row = until(lambda: (lambda r: r if ((r or {}).get('gone') or {}).get('yeelock.cabinet') else None)(d.esp_row(GWID)), 10)
    g = ((row or {}).get('gone') or {}).get('yeelock.cabinet') or {}
    check(g.get('switched_off') is True and g.get('module_off') is False, 'kept as gone, switched off: %r' % g)
    time.sleep(1.5)                                          # what a long poll or two would add
    av = [r for r in events('availability', CAB)]
    check(not av, 'no availability event for it (so no alert): %r' % av)
    check(not [n for n in NOTES if 'cabinet' in n.lower()], 'no alert sent: %r' % NOTES)
    check((d.live.get(CAB) or {}).get('availability') == 'offline', 'its device offline, quietly: %r' % d.live.get(CAB))
    check(d._esp_module_off(CAB) is True, 'off on purpose, not a problem (as a module switched off)')
    st = d.status()
    check(CAB not in {x['id'] for x in st['devices']}, 'not among the devices that need attention')
    dash = d.esp_dashboard()
    gwd = next(x for x in dash['gateways'] if x['id'] == GWID)
    check(gwd['gone'] == 0 and gwd['kept_off'] == 1, 'the gateway card: no "gone" warning, kept apart: %r'
          % {k: gwd[k] for k in ('gone', 'kept_off')})
    check(CAB not in {x['id'] for x in dash['entities']}, 'no "gone" card of its own on the dashboard')
    said = [r[2] for r in events()[ev0:] if r[0] == 'device']
    check(any('switched off on the gateway: Medicine cabinet (kept)' in x for x in said) and not any('gone: Medicine' in x for x in said),
          'the gateway\'s event says switched off, not gone: %r' % said)
    check(not [r for r in events()[ev0:] if r[1] in ('warn', 'crit')], 'nothing at warn or crit: %r'
          % [r for r in events()[ev0:] if r[1] in ('warn', 'crit')])
    code, out = call('/api/esp', {'action': 'detect', 'id': GWID}, S)
    kg = {k['id']: k for k in out.get('kept_gone') or []}
    check(code == 200 and kg.get('yeelock.cabinet', {}).get('switched_off') is True and not kg['yeelock.cabinet'].get('module_off'),
          'Detect: under "No longer on" as switched off: %r' % out.get('kept_gone'))
    check(not out.get('renamed') and 'yeelock.cabinet' not in (out.get('pending') or []), 'no rename, nothing new')
    check((d.esp_row(GWID).get('use') or {}).get('yeelock.cabinet', True) is not False, 'what was chosen for it is kept')
    check(devs() == devs_before and not (d.store.device(CAB) or {}).get('removed'), 'its device kept: %r' % devs())
    code, out = call('/api/esp/command', {'id': CAB, 'action': 'refresh'}, S)
    check(code != 202, 'a command to it is not sent while it is off: %s %r' % (code, out))
    code, out = call('/api/esp/command', {'id': FRONT, 'action': 'refresh'}, S)
    check(code == 202, 'the other lock works on: %s %r' % (code, out))
    page = (HERE / 'web' / 'index.php').read_text()
    check("'switched off on ' + g.name" in page and 'same.length && !k.switched_off' in page,
          'Detect marks it switched off and offers no re-attach for it')
    check("e.switched_off ? 'Switched off'" in page, 'the gateway\'s window says Switched off')

    print('switched on again')
    NOTES.clear()
    ev1 = len(events())
    gw.lock_switch('yeelock.cabinet', True)
    check(until(lambda: 'yeelock.cabinet' not in (d.esp_row(GWID).get('gone') or {})
                and any(e['id'] == 'yeelock.cabinet' for e in d.esp_used(d.esp_row(GWID))), 10), 'used again, not gone')
    check(until(lambda: ((d.live.get(CAB) or {}).get('payload') or {}).get('battery') == 41
                and (d.live.get(CAB) or {}).get('availability') != 'offline', 8), 'the same device, online, its state')
    check(devs() == devs_before, 'no new device beside it: %r' % devs())
    check('state' in d.store.keys_for(CAB) or 'battery' in d.store.keys_for(CAB), 'its history kept: %r' % d.store.keys_for(CAB))
    time.sleep(1)
    check(not events('availability', CAB), 'no availability event on its way back either: %r' % events('availability', CAB))
    check(not [n for n in NOTES if 'cabinet' in n.lower()], 'no alert on its way back: %r' % NOTES)
    said = [r[2] for r in events()[ev1:] if r[0] == 'device']
    check(not any('new:' in x and 'Medicine' in x for x in said), 'not said as a new thing: %r' % said)
    check(not d.esp_row(GWID).get('pending_new'), 'not waiting to be ticked again: %r' % d.esp_row(GWID).get('pending_new'))
    code, out = call('/api/esp/command', {'id': CAB, 'action': 'refresh'}, S)
    check(code == 202, 'commands reach it again: %s %r' % (code, out))
    gwd = next(x for x in d.esp_dashboard()['gateways'] if x['id'] == GWID)
    check(gwd['gone'] == 0 and gwd['kept_off'] == 0, 'the gateway card clean: %r' % {k: gwd[k] for k in ('gone', 'kept_off')})

    print('taken away for real (deleted on the gateway) is still "gone"')
    with gw.cond:
        gw.entities = [e for e in gw.entities if e['id'] != 'yeelock.front']
        gw.states.pop('yeelock.front', None)
    d.esp_detect(GWID, quiet=True)
    g = (d.esp_row(GWID).get('gone') or {}).get('yeelock.front') or {}
    check(g and not g.get('switched_off') and not g.get('module_off'), 'a lock deleted there is gone, not switched off: %r' % g)
    check(next(x for x in d.esp_dashboard()['gateways'] if x['id'] == GWID)['gone'] == 1, 'and the card says so')
finally:
    try:
        gw.stop()
    except Exception:                                       # noqa: BLE001
        pass
    try:
        d.esp_stop() if hasattr(d, 'esp_stop') else None
    except Exception:                                       # noqa: BLE001
        pass

if bad:
    print('\n%d FAILED' % len(bad))
    sys.exit(1)
print('\nall passed')
sys.exit(0)
