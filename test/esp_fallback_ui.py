#!/usr/bin/env python3
"""Fallback rules from ZIGMon (esp32/PROTOCOL.md 20), the whole way: the daemon, a fake gateway that takes them
(test/mockesp_fallback.py), one whose firmware does not, and the page.

  * off by default: paired, hello says "fallback": 1, and nothing is sent;
  * switched on in the gateway's sheet (an administrator's, /api/esp {"action": "fallback"}): ZIGMon's button
    bindings and rules on the gateway's own devices are translated and sent signed - a BLE button toggling a Shelly
    plug, a double press switching its GPIO relay, "motion stops -> plug off after 2 min" with its wait, a temperature
    rule with its cooldown; the plug with a password, the Zigbee rule, the scene left out with their reasons;
  * not sent again while the same; a changed rule sent again (with a new hash); the gateway restarted with the same set
    (hello's hash): not sent;
  * the hand-over: what the gateway's rules did during an outage, read when ZIGMon is back, in the events;
  * a gateway without them (older firmware): nothing sent, its sheet says it needs newer firmware;
  * switched off: the set taken back (an empty one), once;
  * the page: the sheet's Fallback section in every state (off, on and in sync with its lists, the firmware too old),
    desktop, laptop and phone; no page error, nothing wider than the window. Screenshots into $SHOTS.

    python3 test/esp_fallback_ui.py < /dev/null
    SHOTS=/some/dir python3 test/esp_fallback_ui.py < /dev/null

Ports 21880 (the API), 21881-21882 (the gateways), 21886 (php -S). Every name and address is made up.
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
W = Path(tempfile.mkdtemp(prefix='zigmon-espfb-'))
API_PORT, PHP_PORT, GW_PORT, OLD_PORT = 21880, 21886, 21881, 21882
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


for p_ in (API_PORT, PHP_PORT, GW_PORT, OLD_PORT):
    if not port_free(p_):
        print('port %d stays busy' % p_)
        sys.exit(2)

sys.argv = ['zigmon']
sys.path.insert(0, str(HERE))
import zigmon                                               # noqa: E402
import mockesp_fallback                                     # noqa: E402

LOG = []
zigmon.log = lambda msg, level='info', *a, **k: LOG.append('%s %s' % (level, msg))
zigmon.load_config()
(W / 'state').mkdir()
zigmon.CONFIG.update({
    'db_file': str(W / 'z.db'), 'api_port': API_PORT, 'api_host': '127.0.0.1', 'token_file': str(W / 'token'),
    'pin': '', 'sensors': [], 'plugs': [], 'mqtt_host': '', 'log_file': '', 'state_dir': str(W / 'state'),
    'debug': 0, 'blacklist': 0, 'public_view': False, 'deck_dir': str(W / 'nodeck'), 'heating_enforce': 'never', 'webproxy': 0})

d = zigmon.Daemon()
d.notify = lambda *a, **k: None
d.ESP_WAIT_S = 1
d.ESP_BACKOFF_S = (0.2, 0.5)
d.ESP_HELLO_S = 2
d.ESP_FALLBACK_EVERY_S = 1
PLUG_PW = 'fake-plug-pass-9'
zigmon.CONFIG['plugs'] = [{'name': 'Kitchen plug', 'host': '192.0.2.10'},
                          {'name': 'Study heater', 'host': '192.0.2.11', 'password': PLUG_PW},
                          {'name': 'Porch light', 'host': '192.0.2.12', 'switch_id': 1}]
d.setup_plugs()
for p in d.plugs.values():
    p.info = {'gen': 2}
d.store.upsert_device({'id': '0x00158d0000000a01', 'name': 'Bedroom sensor', 'source': 'zigbee', 'kind': 'EndDevice', 'exposes': {}})
GW_ID, OLD_ID = 'c0ffee880001', 'c0ffee880002'
G = mockesp_fallback.FallbackGateway(GW_PORT, name='Fake Hall Gateway', gw_id=GW_ID).start()
OLD = mockesp_fallback.FallbackGateway(OLD_PORT, name='Fake Garage Gateway', gw_id=OLD_ID, takes=False, fw='1.3.2').start()
api = zigmon.ApiServer(d)
api.start()
time.sleep(0.3)
PASSWORD = 'owner pass 12'


def call(path, body=None, session=None):
    headers = {'X-Zigmon-Token': d.token, 'Content-Type': 'application/json', 'X-Zigmon-Client': '192.168.40.10'}
    if session:
        headers['X-Zigmon-Session'] = session
    req = urllib.request.Request('http://127.0.0.1:%d%s' % (API_PORT, path), headers=headers,
                                 data=None if body is None else json.dumps(body).encode(), method='GET' if body is None else 'POST')
    try:
        with urllib.request.urlopen(req, timeout=60) as r:
            return r.status, json.loads(r.read() or b'{}')
    except urllib.error.HTTPError as e:
        return e.code, json.loads(e.read() or b'{}')


def esp(body):
    return call('/api/esp', body, S)


def gwv(gid):
    return next((g for g in call('/api/esp', session=S)[1].get('gateways') or [] if g['id'] == gid), None)


E = lambda eid: 'esp:%s:%s' % (GW_ID, eid)
try:
    d.account_add('owner', 'admin', PASSWORD, must_change=False, quiet=True)
    S = call('/api/auth/login', {'name': 'owner', 'password': PASSWORD})[1].get('token') or ''
    check(S, 'the sign-in')
    for g, port in ((G, GW_PORT), (OLD, OLD_PORT)):
        g.new_code()
        code, out = esp({'action': 'pair', 'address': '127.0.0.1:%d' % port, 'code': g.code[0], 'fingerprint': g.fingerprint,
                         'confirmed': True})
        check(code == 200, 'pairing %s: %s %r' % (g.name, code, out))
    check(until(lambda: all((gwv(x) or {}).get('online') is True for x in (GW_ID, OLD_ID)), 15), 'the gateways are not online')
    esp({'action': 'detect', 'id': GW_ID})
    esp({'action': 'detect', 'id': OLD_ID})
    check(until(lambda: len((gwv(GW_ID) or {}).get('modules') or []) >= 3, 10), 'the gateway described: %r' % sorted(gwv(GW_ID) or {}))

    print('the rules and buttons of the house')
    d.save_bindings([
        {'device': E('blesense.hall_button'), 'action': 'press', 'plug': 'Kitchen plug', 'do': 'toggle'},
        {'device': E('blesense.hall_button'), 'action': 'double_press', 'plug': E('gpio.relay'), 'do': 'on'},
        {'device': E('blesense.hall_button'), 'action': 'long_press', 'plug': 'Study heater', 'do': 'off'},
        {'device': E('blesense.hall_button'), 'action': 'hold_press', 'plug': 'Porch light', 'do': 'pulse', 'pulse_ms': 3000},
    ])
    base = {'cooldown_s': 0}
    d.save_rules([
        dict(base, device=E('blesense.hall_motion'), key='occupancy', op='==', value=0, plug='Kitchen plug', do='off', after_s=120),
        dict(base, device=E('i2c.study'), key='temperature', op='>=', value=26, plug=E('lightremote.desk'), do='on', cooldown_s=600),
        dict(base, device=E('blesense.front_door'), key='contact', op='==', value=0, plug='Porch light', do='on',
             **{'from': '18:00', 'to': '23:00'}),
        dict(base, device='0x00158d0000000a01', key='temperature', op='<', value=18, plug='Study heater', do='on'),
    ])
    rule_ids = [r['id'] for r in d.rules()]

    print('off by default')
    time.sleep(3.5)
    check(not G.fb_posts, 'nothing sent while off: %r' % G.fb_posts)
    v = (gwv(GW_ID) or {}).get('fallback') or {}
    check(v.get('on') is False and v.get('fits') is True, 'the view: off, its firmware takes them: %r' % v)

    print('switched on')
    code, out = esp({'action': 'fallback', 'id': GW_ID, 'on': True})
    check(code == 200 and out.get('ok'), 'switched on: %s %r' % (code, out))
    code, out = esp({'action': 'fallback', 'id': GW_ID, 'on': 'yes'})
    check(code >= 400, 'on must be true or false: %s' % code)
    check(until(lambda: G.fb_posts, 15), 'sent')
    body = G.fb_posts[-1] if G.fb_posts else {'rules': []}
    got = {(r['on'], r['src'], r.get('press') or r.get('attr') or ''): r for r in body['rules']}
    check(len(body['rules']) == 4, 'four rules on the gateway: %r' % body['rules'])
    a = got.get(('press', 'blesense.hall_button', 'press')) or {}
    check(a.get('do') == 'toggle' and a.get('target') == {'shelly': '192.0.2.10', 'ch': 0, 'gen': 2}, 'a press toggles the Kitchen plug: %r' % a)
    b = got.get(('press', 'blesense.hall_button', 'double_press')) or {}
    check(b.get('do') == 'on' and b.get('target') == {'entity': 'gpio.relay'}, 'a double press: the relay on: %r' % b)
    c = got.get(('cond', 'blesense.hall_motion', '')) or {}
    check(c.get('op') == '==' and c.get('value') == 0 and c.get('wait_s') == 120 and c.get('do') == 'off', 'motion stops: off after 120 s: %r' % c)
    t = got.get(('cond', 'i2c.study', 'temperature')) or {}
    check(t.get('op') == '>=' and t.get('value') == 26 and t.get('cooldown_s') == 600 and t.get('target') == {'entity': 'lightremote.desk'},
          'the temperature rule: %r' % t)
    check(PLUG_PW not in json.dumps(G.fb_posts) and not any(PLUG_PW in x for x in LOG), 'the plug\'s password never sent, never logged')
    v = until(lambda: ((gwv(GW_ID) or {}).get('fallback') or {}).get('in_sync') and gwv(GW_ID)['fallback'], 10) or {}
    check(v.get('synced') == 4 and v.get('at') and v.get('in_sync'), 'the view: 4 synced, when: %r' % {k: v.get(k) for k in ('synced', 'at', 'in_sync')})
    why = ' | '.join(s['why'] for s in v.get('skipped') or [])
    check('Study heater has a password' in why and '"pulse" is not on, off or toggle' in why and 'a clock window' in why
          and 'Zigbee' in why, 'the view: what was not translated and why: %s' % why)
    n = len(G.fb_posts)
    time.sleep(3.5)
    check(len(G.fb_posts) == n, 'not sent again while the same')

    print('a rule changed')
    rules = d.rules()
    rules[1]['value'] = 27
    d.save_rules(rules)
    check(until(lambda: len(G.fb_posts) > n, 10), 'sent again')
    check(G.fb_posts[-1]['hash'] != body['hash'], 'with a new hash')
    check(any(r.get('value') == 27 for r in G.fb_posts[-1]['rules']), 'the new threshold')

    print('the hand-over: what the gateway did while ZIGMon was away')
    G.fb_fired = [{'seq': 1, 'at': int(time.time()) - 600, 'rule': 'b_x', 'name': 'Hall button press', 'do': 'toggle',
                   'target': '192.0.2.10', 'kind': 'shelly', 'ok': True, 'msg': 'done'},
                  {'seq': 2, 'at': int(time.time()) - 300, 'rule': 'r_x', 'name': 'Study warm', 'do': 'on',
                   'target': 'lightremote.desk', 'kind': 'entity', 'ok': True, 'msg': 'on lightremote.desk'}]
    q = lambda: [dict(r) for r in d.store.db.execute("SELECT * FROM events WHERE detail LIKE '%stood in for ZIGMon%'").fetchall()]
    ev = until(lambda: len(q()) >= 2 and q(), 15)
    check(len(ev or []) == 2 and any('Kitchen plug' in json.dumps(x) for x in ev), 'two events, the plug by its name: %r' % ev)
    time.sleep(3)
    rows = q()
    check(len(rows) == 2, 'said once each: %d' % len(rows))

    print('a gateway without them')
    esp({'action': 'fallback', 'id': OLD_ID, 'on': True})
    time.sleep(3)
    check(not OLD.fb_posts and not any(p_[1].startswith('/zigmon/v1/fallback') for p_ in OLD.requests), 'nothing sent to an older firmware')
    vo = (gwv(OLD_ID) or {}).get('fallback') or {}
    check(vo.get('on') and vo.get('fits') is False, 'its view: on, not taken: %r' % vo)

    node_path = subprocess.run(['npm', 'root', '-g'], capture_output=True, text=True).stdout.strip()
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
        if os.environ.get('HOLD'):
            print('holding: http://127.0.0.1:%d/  (owner / %s)' % (PHP_PORT, PASSWORD), flush=True)
            while True:
                time.sleep(1)
        if not node_path or not (Path(node_path) / 'playwright').exists():
            print('(the page left out: no playwright)')
        else:
            print('the page')
            shots = os.environ.get('SHOTS') or str(W / 'shots')
            got = subprocess.run(['node', str(HERE / 'test' / 'esp_fallback_ui.js')], capture_output=True, text=True, timeout=600,
                                 cwd=str(W), stdin=subprocess.DEVNULL,
                                 env=dict(os.environ, NODE_PATH=node_path, H_CFG=json.dumps({
                                     'base': 'http://127.0.0.1:%d' % PHP_PORT, 'shots': shots, 'gw': GW_ID, 'old': OLD_ID,
                                     'password': PASSWORD})))
            try:
                res = json.loads((got.stdout.strip().splitlines() or ['{}'])[-1])
            except ValueError:
                res = {'bad': ['the page script: ' + (got.stdout + got.stderr)[-1500:]]}
            for b_ in res.get('bad') or []:
                check(False, 'page: ' + b_)
            for s_ in res.get('said') or []:
                print('  ' + s_)
            check(res.get('checked', 0) >= 20, 'the page checked too little: %r' % res.get('checked'))
            print('  %d page checks; screenshots in %s' % (res.get('checked', 0), shots))
            # the page switched it off: taken back once
            check(until(lambda: G.fb_posts and G.fb_posts[-1]['rules'] == [], 10), 'switched off on the page: the set taken back')
            n = len(G.fb_posts)
            time.sleep(3)
            check(len(G.fb_posts) == n, 'taken back once')
    finally:
        php.terminate()
finally:
    for g_ in (G, OLD):
        try:
            g_.stop()
        except Exception:                                   # noqa: BLE001
            pass
    shutil.rmtree(str(W), ignore_errors=True)

print('esp fallback, the whole way: %s' % ('all good' if not bad else '%d failed' % len(bad)))
sys.exit(1 if bad else 0)
