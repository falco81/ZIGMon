#!/usr/bin/env python3
"""Firmware 1.3.0: ZIGMon's side of an IKK / EYLM SN-RF002 remote followed by the Light remotes module, RECEIVE ONLY
(esp32/PROTOCOL.md 11.9.6), against test/mockesp_lightremote.py (rf002=True).

  * the remote is a button pressed elsewhere (an input button): its presses are its keys' names, offered to the
    Buttons editor; a press fires the button bindings, reaches the rules (key "action") and is in the action history;
    a rule on it switches another lamp;
  * its lamp is a light with no actions (receive only): its assumed state follows the presses (on, brighter, night,
    off); ZIGMon's command to it is refused by the gateway with the reason;
  * the Stream Deck: the remote as a button item with its last press, the lamp as a light item with nothing to set.

    python3 test/review563_lightremote_rf002.py < /dev/null

Ports 21310 (the API) and 21311 (the fake gateway). Every name and ID is made up.
"""
import json
import socket
import sys
import tempfile
import threading
import time
import urllib.error
import urllib.request
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(HERE / 'test'))
W = Path(tempfile.mkdtemp(prefix='zigmon-rf002-'))
API_PORT, HALL_PORT = 21310, 21311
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


for p in (API_PORT, HALL_PORT):
    if not port_free(p):
        print('port %d stays busy' % p)
        sys.exit(2)

sys.argv = ['zigmon']
sys.path.insert(0, str(HERE))
import zigmon                                               # noqa: E402
import mockesp_lightremote                                  # noqa: E402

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
d.ESP_WAIT_S = 1
d.ESP_BACKOFF_S = (0.2, 0.5)
d.ESP_CERT_BACKOFF_S = 0.5
d.ESP_HELLO_S = 2
d.ESP_RESULT_S = 8
FIRED, RULED = [], []
_fire, _rules = d.fire_bindings, d.queue_rules
d.fire_bindings = lambda dev, name, action: (FIRED.append((dev, action)), _fire(dev, name, action))
d.queue_rules = lambda dev, name, values: (RULED.append((dev, dict(values))), _rules(dev, name, values))
HALL_ID = 'c0ffee12ab34'
hall = mockesp_lightremote.LightGateway(HALL_PORT, name='Hall gateway', gw_id=HALL_ID, rf002=True).start()
threading.Thread(target=d.rule_worker, daemon=True).start()
api = zigmon.ApiServer(d)
api.start()
time.sleep(0.3)


def dev(eid):
    return 'esp:%s:%s' % (HALL_ID, eid)


RC, LAMP, BED = dev('lightremote.desk_rc'), dev('lightremote.desk_rc_1'), dev('lightremote.bedroom_1')


def call(path, body=None, session=None):
    headers = {'X-Zigmon-Token': d.token, 'Content-Type': 'application/json', 'X-Zigmon-Client': '192.168.40.10'}
    if session:
        headers['X-Zigmon-Session'] = session
    req = urllib.request.Request('http://127.0.0.1:%d%s' % (API_PORT, path), headers=headers,
                                 data=None if body is None else json.dumps(body).encode(),
                                 method='GET' if body is None else 'POST')
    try:
        with urllib.request.urlopen(req, timeout=60) as r:
            return r.status, json.loads(r.read() or b'{}')
    except urllib.error.HTTPError as e:
        return e.code, json.loads(e.read() or b'{}')


def esp(body, session=None):
    return call('/api/esp', body, session or S)


def gwv():
    return next((g for g in call('/api/esp', session=S)[1].get('gateways') or [] if g['id'] == HALL_ID), None)


def ents():
    return {e['id']: e for e in d.status()['esp']['entities']}


def live(dev_id):
    return (d.live.get(dev_id) or {}).get('payload') or {}


def events():
    d.store.flush(10)
    with d.store.lock:
        return d.store.db.execute('SELECT kind, detail, device, ts FROM events ORDER BY id').fetchall()


try:
    d.account_add('owner', 'admin', 'owner pass 12', must_change=False, quiet=True)
    S = call('/api/auth/login', {'name': 'owner', 'password': 'owner pass 12'})[1].get('token') or ''
    check(S, 'the sign-in')

    print('the gateway, the module on')
    hall.new_code()
    code, out = esp({'action': 'pair', 'address': '127.0.0.1:%d' % HALL_PORT, 'code': hall.code[0],
                     'fingerprint': hall.fingerprint, 'confirmed': True})
    check(code == 200, 'pairing: %s %r' % (code, out))
    check(until(lambda: (gwv() or {}).get('online') is True, 8), 'not online')
    esp({'action': 'detect', 'id': HALL_ID})
    code, out = esp({'action': 'module', 'id': HALL_ID, 'module': 'lightremote', 'on': True})
    check(code == 200 and hall.lr_on, 'lightremote on: %s %r' % (code, out))
    check(until(lambda: {RC, LAMP, BED} <= set(ents()), 8), 'the remote and its lamp: %r' % sorted(ents()))

    # ---- 1. the remote: a button pressed elsewhere ------------------------------------------------------
    print('the remote: its presses are actions')
    e = ents().get(RC) or {}
    check(e.get('type') == 'button' and not e.get('actions'), 'the remote: a button with no actions: %r' % e)
    devrow = d.store.device(RC) or {}
    vals = ((devrow.get('exposes') or {}).get('action') or {}).get('values') or []
    check({'on', 'off', 'up', 'night', 'a_on', 'a_off'} <= set(vals), 'the Buttons editor is offered its keys: %r' % devrow.get('exposes'))
    code, out = call('/api/bindings', {'bindings': [{'device': RC, 'action': 'night', 'plug': BED, 'do': 'off'}]}, S)
    check(code == 200, 'a binding: the remote\'s night key switches the bedroom off: %s %r' % (code, out))
    time.sleep(0.4)
    n0, r0, c0 = len(FIRED), len(RULED), len(hall.lr_cmds)
    hall.lr_rf002_press('on')
    check(until(lambda: (RC, 'on') in FIRED[n0:], 6), 'the press fired the bindings: %r' % FIRED[n0:])
    check(until(lambda: any(dv == RC and v.get('presses') == 1 for dv, v in RULED[r0:]), 4),
          'the press reached the rules (its count): %r' % RULED[r0:])
    check(until(lambda: any(k == 'action' and t == 'on' and dv == RC for k, t, dv, _ in events()), 4), 'the press in the action history')
    check(until(lambda: live(LAMP).get('state') == 'on' and live(LAMP).get('source') == 'heard', 4),
          'its lamp follows (assumed on): %r' % live(LAMP))
    hall.lr_rf002_press('up')
    check(until(lambda: (RC, 'up') in FIRED[n0:], 6), 'a second key: %r' % FIRED[n0:])
    check(not any(c[0] == 'lightremote.bedroom_1' for c in hall.lr_cmds[c0:]), 'the binding fired on another key: %r' % hall.lr_cmds[c0:])
    hall.lr_rf002_press('night')
    check(until(lambda: any(c[0] == 'lightremote.bedroom_1' and c[1] == 'off' for c in hall.lr_cmds[c0:]), 8),
          'the binding did not switch the bedroom off: %r' % hall.lr_cmds[c0:])
    check(until(lambda: live(LAMP).get('mode') == 'night', 4), 'its lamp in night mode: %r' % live(LAMP))
    hall.push('lightremote.desk_rc', 'state')     # its state read again: no press
    n1 = len(FIRED)
    time.sleep(0.8)
    check(not [f for f in FIRED[n1:] if f[0] == RC], 'a state read again is no press: %r' % FIRED[n1:])
    call('/api/bindings', {'bindings': []}, S)

    # ---- 2. its lamp: receive only -----------------------------------------------------------------------
    print('its lamp: receive only')
    le = ents().get(LAMP) or {}
    check(le.get('type') == 'light' and not le.get('actions') and le.get('assumed') is True, 'the lamp, no actions: %r' % le)
    code, out = call('/api/esp/command', {'id': LAMP, 'action': 'on'}, S)
    check(code >= 400, 'a command to the receive-only lamp: %s %r' % (code, out))
    check(not any(c[0] == 'lightremote.desk_rc_1' for c in hall.lr_cmds), 'something was sent to it: %r' % hall.lr_cmds)

    # ---- 3. the Stream Deck ---------------------------------------------------------------------------------
    print('the Stream Deck')
    time.sleep(0.4)
    items = {it['id']: it for it in d.deck_items(fresh=True)}
    bi = items.get(RC) or {}
    check(bi.get('icon') == 'button' and 'night' in json.dumps(bi.get('state') or {}),
          'the remote on the deck with its last press: %r' % bi)
    li = items.get(LAMP) or {}
    check(li.get('kind') == 'light' and not [a for a in li.get('actions') or [] if a in ('on', 'off', 'toggle', 'set', 'step')]
          and all(a.get('readonly') for a in li.get('attrs') or []), 'the lamp on the deck, nothing to set: %r' % li)
    check(li.get('state', {}).get('on') is True and li['state']['attrs'].get('assumed') is True, 'the lamp\'s state on the deck: %r' % li.get('state'))
finally:
    try:
        hall.close()
    except Exception:
        pass
    try:
        d.store.flush(5)
    except Exception:
        pass

print('FAILED: %d' % len(bad) if bad else 'all good')
sys.exit(1 if bad else 0)
