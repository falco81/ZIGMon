#!/usr/bin/env python3
"""(esp32 PROTOCOL.md 26.3 / 26.4) The screens ZIGMon lays out, on an M5Stack Core2's touch display - the daemon's side,
against fake gateways (test/mockesp.py): a Core2 whose firmware draws them (hello "pscreens"), a Core2 whose firmware
does not yet, a Raspberry Pi (the Pirate Audio HAT, as before) and a plain ESP32-S3:

  * the sheet's Display section is there for the Core2 too, with its display's geometry (320 x 240, the grid's place,
    touch) - the Pi keeps 240 x 240 and its own grid;
  * the screens go to the Core2's screen module (POST m/screen/screens, then m/screen/values at each refresh), each
    widget showing a runnable item carries "run" (and "hold" when ZIGMon asks a hold for it); a reading, a widget
    without an item, an item the deck's grants do not let it run: no "run". The Pi's layout has no "run" (no touch)
    and still goes to m/pirateaudio/screens;
  * a Core2 whose firmware does not draw them is sent nothing, and the sheet says why;
  * a tap (the gateway event "screen_press" with the widget) runs the item with the deck's grants - the LED flips; a
    widget not on that screen, or one that shows another item, is refused; X / Y work as on the Pi; an item that asks a
    hold: a short tap refused, a held one runs; without the grant nothing runs;
  * the page: the Core2's Display section draws its screens 320 x 240, the grid's boxes where the Core2 draws them, a
    widget's panel says a tap runs it; the Pi's still 240 x 240 (test/review595_core2_screens_ui.js).

    TMPDIR=/tmp/zp PYTHONNOUSERSITE=1 python3 test/review595_core2_screens.py < /dev/null

Fails before: no geometry, the Core2 had no Display section and was never sent screens, no "run", no "screen_press".
Ports 25950 (the API), 25951-25954 (the fake gateways), 25956 (php -S). Every name is made up.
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
W = Path(tempfile.mkdtemp(prefix='zigmon-c2s-'))
API_PORT, C2_PORT, OLD_PORT, PI_PORT, S3_PORT, PHP_PORT = 25950, 25951, 25952, 25953, 25954, 25956
C2, OLD, PI, S3 = 'c0c0c0c0c2a1', 'c0c0c0c0c2a2', 'c0c0c0c0c2a3', 'c0c0c0c0c2a4'
bad = []


def check(ok, what):
    print(('ok    ' if ok else 'FAIL  ') + what)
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


sys.argv = ['zigmon']
sys.path.insert(0, str(HERE))
import zigmon                                               # noqa: E402
import mockesp                                              # noqa: E402

LOG = []
zigmon.log = lambda msg, level='info', *a, **k: LOG.append('%s %s' % (level, msg))
zigmon.load_config()
(W / 'state').mkdir()
zigmon.CONFIG.update({
    'db_file': str(W / 'z.db'), 'api_port': API_PORT, 'api_host': '127.0.0.1', 'token_file': str(W / 'token'),
    'pin': '', 'sensors': [], 'plugs': [], 'log_file': '', 'state_dir': str(W / 'state'), 'mqtt_host': '127.0.0.1',
    'mqtt_port': 1, 'debug': 0, 'blacklist': 0, 'public_view': False, 'deck_dir': str(W / 'nodeck'),
    'heating_enforce': 'never'})

d = zigmon.Daemon()
d.notify = lambda *a, **k: None
api = zigmon.ApiServer(d)
api.start()
time.sleep(0.3)
PS = {'w': 320, 'h': 240, 'module': 'screen', 'touch': True}
c2 = mockesp.FakeGateway(C2_PORT, name='Desk Core', gw_id=C2, fw='1.15.6', board='m5stack-core2', pscreens=PS).start()
old = mockesp.FakeGateway(OLD_PORT, name='Old Core', gw_id=OLD, fw='1.15.5', board='m5stack-core2').start()
pi = mockesp.FakeGateway(PI_PORT, name='Desk Pi', gw_id=PI, fw='1.15.5', model='linux', board='rpi-zero2w').start()
s3 = mockesp.FakeGateway(S3_PORT, name='Plain S3', gw_id=S3, fw='1.15.5').start()
GWS = ((c2, C2_PORT, 'Desk Core'), (old, OLD_PORT, 'Old Core'), (pi, PI_PORT, 'Desk Pi'), (s3, S3_PORT, 'Plain S3'))


def call(path, body=None, session=None):
    h = {'X-Zigmon-Token': d.token, 'Content-Type': 'application/json', 'X-Zigmon-Client': '192.168.40.10'}
    if session:
        h['X-Zigmon-Session'] = session
    req = urllib.request.Request('http://127.0.0.1:%d%s' % (API_PORT, path), headers=h,
                                 data=None if body is None else json.dumps(body).encode(),
                                 method='GET' if body is None else 'POST')
    try:
        with urllib.request.urlopen(req, timeout=60) as r:
            return r.status, json.loads(r.read() or b'{}')
    except urllib.error.HTTPError as e:
        try:
            return e.code, json.loads(e.read() or b'{}')
        except ValueError:
            return e.code, {}


def last_layout(gw, rev):
    return until(lambda: gw.ps_screens and gw.ps_screens[-1].get('rev') == rev and gw.ps_screens[-1], 10)


S = ''
try:
    d.account_add('owner', 'admin', 'owner pass 12', must_change=False, quiet=True)
    S = call('/api/auth/login', {'name': 'owner', 'password': 'owner pass 12'})[1].get('token') or ''
    check(bool(S), 'signed in')
    for gw, port, name in GWS:
        code, out = call('/api/esp', {'action': 'pair', 'address': '127.0.0.1:%d' % port, 'code': gw.new_code(),
                                      'fingerprint': gw.fingerprint, 'confirmed': True, 'name': name}, S)
        check(code == 200, 'pairing %s: %s' % (name, code))
        call('/api/esp', {'action': 'detect', 'id': gw.gw_id}, S)
    check(until(lambda: all(d._esp_rt_of(g.gw_id).get('online') for g, _p, _n in GWS), 20), 'all four online')
    check(until(lambda: any(e['id'] == 'led.status' for e in d.esp_used(d.esp_row(C2))), 15), 'the Core2 described')

    print('the display of each gateway')
    code, v = call('/api/esp', {'action': 'ps_get', 'id': C2}, S)
    geo = v.get('geo') or {}
    check(code == 200 and v.get('board') is True and v.get('fits') is True, 'the Core2 has a display for them: %s %r' % (code, {k: v.get(k) for k in ('board', 'fits')}))
    check(geo.get('w') == 320 and geo.get('h') == 240 and geo.get('touch') is True and geo.get('module') == 'screen'
          and (geo.get('gx'), geo.get('gy'), geo.get('cw'), geo.get('ch')) == (4, 28, 52, 33), 'its geometry: %r' % geo)
    gpi = call('/api/esp', {'action': 'ps_get', 'id': PI}, S)[1]
    check(gpi.get('board') is True and gpi.get('fits') is True and (gpi.get('geo') or {}).get('w') == 240
          and (gpi['geo'].get('gx'), gpi['geo'].get('gy'), gpi['geo'].get('cw'), gpi['geo'].get('ch')) == (6, 30, 38, 32)
          and gpi['geo'].get('touch') is False, 'the Pi keeps its 240 x 240: %r' % gpi.get('geo'))
    gold = call('/api/esp', {'action': 'ps_get', 'id': OLD}, S)[1]
    check(gold.get('board') is True and gold.get('fits') is False, 'an older Core2: a display, but its firmware does not draw them: %r'
          % {k: gold.get(k) for k in ('board', 'fits')})
    check(call('/api/esp', {'action': 'ps_get', 'id': S3}, S)[1].get('board') is False, 'the S3 has no display')
    cat = v.get('catalog') or []
    lid = next((it['id'] for it in cat if it.get('cap') == 'switch' and C2 in it['id']), None) or \
        next((it['id'] for it in cat if it.get('cap') == 'switch' and 'Status LED' in (it.get('name') or '')), None)
    check(lid is not None, 'a Status LED in the catalogue: %r' % lid)
    lid = lid or 'x'
    led_gw = next(g for g, _p, _n in GWS if g.gw_id in lid) if any(g.gw_id in lid for g, _p, _n in GWS) else c2

    print('kept and pushed to the Core2\'s screen module')
    caps = d.deck_default_caps()
    caps['switch'] = {'on': True, 'all': True, 'targets': [], 'hold': False}
    screens = [
        {'id': 'home', 'name': 'Domů', 'refresh_s': 2, 'x': {'run': lid, 'label': 'LED'},
         'widgets': [{'id': 'led', 'type': 'value', 'at': [0, 0, 3, 3], 'item': lid, 'label': 'Status LED'},
                     {'id': 'lamp', 'type': 'state', 'at': [3, 0, 3, 3], 'item': lid},
                     {'id': 'gws', 'type': 'gateways', 'at': [0, 3, 6, 2]},
                     {'id': 'note', 'type': 'text', 'at': [0, 5, 6, 1], 'text': 'Bins tonight'}]},
        {'id': 'xy', 'name': 'Buttons', 'y': {'run': lid, 'label': 'LED'}}]
    for gw in (c2, old, pi):
        code, out = call('/api/esp', {'action': 'ps_set', 'id': gw.gw_id, 'screens': screens, 'caps': caps}, S)
        check(code == 200 and out.get('rev') == 1, 'kept for %s: %s %r' % (gw.name, code, out))
    lay = last_layout(c2, 1)
    check(bool(lay), 'the Core2 took them at m/screen/screens: %r' % c2.ps_screens[-1:])
    w = {x['id']: x for x in ((lay or {}).get('screens') or [{}])[0].get('widgets') or []}
    check(w.get('led', {}).get('run') == lid and w['led'].get('hold') is False, 'the value runs its item, no hold: %r' % w.get('led'))
    check(w.get('lamp', {}).get('run') == lid, 'the lamp runs its item: %r' % w.get('lamp'))
    check('run' not in w.get('gws', {}) and 'run' not in w.get('note', {}), 'the gateways list and the text run nothing')
    auto = ((lay or {}).get('screens') or [{}, {}])[1].get('widgets') or []
    check(len(auto) == 1 and auto[0]['id'] == '_y' and auto[0].get('run') == lid, 'a screen of Y only: its lamp runs it: %r' % auto)
    check(lay and lay['screens'][0].get('x') == {'run': lid, 'label': 'LED', 'hold': False}, 'X kept: %r' % (lay or {}).get('screens'))
    lpi = last_layout(pi, 1)
    check(bool(lpi) and not any('run' in x for sc in lpi['screens'] for x in sc['widgets']), 'the Pi (no touch): no "run": %r'
          % ((lpi or {}).get('screens') or [{}])[0].get('widgets'))
    time.sleep(1.5)
    check(not old.ps_screens, 'nothing sent to the older Core2')
    check('firmware' in (d._esp_rt_of(OLD).get('ps_error') or '') and 'firmware' in
          (call('/api/esp', {'action': 'ps_get', 'id': OLD}, S)[1].get('error') or ''), 'the sheet says why: %r' % d._esp_rt_of(OLD).get('ps_error'))
    check(not s3.ps_screens, 'nothing pushed to the S3')

    print('values at the refresh, to m/screen/values')
    n0 = len(c2.ps_values)
    check(until(lambda: len(c2.ps_values) > n0 and any(x['id'] == 'led' for x in c2.ps_values[-1]['widgets']), 12),
          'the values came: %r' % c2.ps_values[-1:])

    print('a tap')
    before = led_gw.states['led.status'].get('value')
    c2.push_gateway('screen_press', {'screen': 'home', 'widget': 'led', 'run': lid, 'rev': 1, 'held_ms': 0})
    check(until(lambda: led_gw.states['led.status'].get('value') != before, 10), 'a tap on the value flipped the LED: %r -> %r'
          % (before, led_gw.states['led.status'].get('value')))
    # (the LED's action is "on": a second tap runs it again without a change - what ran is in the log)
    n0 = len(LOG)
    c2.push_gateway('screen_press', {'screen': 'xy', 'widget': '_y', 'run': lid, 'rev': 1, 'held_ms': 0})
    check(until(lambda: any('screen xy, widget _y of %s' % lid in x and x.endswith('ran') for x in LOG[n0:]), 10),
          'a tap on the lamp of a Y-only screen ran it: %r' % [x for x in LOG[n0:] if 'screen xy' in x])
    n0 = len(LOG)
    c2.push_gateway('screen_press', {'screen': 'home', 'button': 'x', 'run': lid, 'rev': 1, 'held_ms': 0})
    check(until(lambda: any('screen home, X of %s' % lid in x and x.endswith('ran') for x in LOG[n0:]), 10),
          'X in the top row ran it: %r' % [x for x in LOG[n0:] if 'screen home' in x])
    for one, why in (({'screen': 'home', 'widget': 'nope', 'run': lid}, 'a widget not on the screen'),
                     ({'screen': 'home', 'widget': 'gws', 'run': lid}, 'a widget without that item'),
                     ({'screen': 'xy', 'widget': 'led', 'run': lid}, 'a widget of another screen'),
                     ({'screen': 'home', 'widget': 'led', 'run': 'zigbee:other'}, 'another item than the widget shows')):
        n1 = len(LOG)
        before = led_gw.states['led.status'].get('value')
        c2.push_gateway('screen_press', dict(one, rev=1))
        check(until(lambda: any('that it does not have' in x for x in LOG[n1:]), 6) and
              led_gw.states['led.status'].get('value') == before, 'refused: %s' % why)

    print('an item that asks a hold')
    caps['switch'] = {'on': True, 'all': True, 'targets': [], 'hold': True}
    code, out = call('/api/esp', {'action': 'ps_set', 'id': C2, 'screens': screens, 'caps': caps}, S)
    rv = out.get('rev')
    lay2 = last_layout(c2, rv)
    w2 = {x['id']: x for x in ((lay2 or {}).get('screens') or [{}])[0].get('widgets') or []}
    check(w2.get('led', {}).get('hold') is True, 'the widget asks a hold: %r' % w2.get('led'))
    n2 = len(LOG)
    c2.push_gateway('screen_press', {'screen': 'home', 'widget': 'led', 'run': lid, 'rev': rv, 'held_ms': 0})
    check(until(lambda: any('Hold the key to confirm' in x for x in LOG[n2:]), 10) and
          not any('asked by Stream Deck' in x for x in LOG[n2:]), 'a short tap refused: %r' % LOG[n2:])
    n3 = len(LOG)
    c2.push_gateway('screen_press', {'screen': 'home', 'widget': 'led', 'run': lid, 'rev': rv, 'held_ms': 700})
    check(until(lambda: any('asked by Stream Deck' in x for x in LOG[n3:]), 10), 'a held tap ran it: %r' % LOG[n3:])

    print('without the grant')
    caps['switch'] = {'on': False, 'all': False, 'targets': [], 'hold': False}
    code, out = call('/api/esp', {'action': 'ps_set', 'id': C2, 'screens': screens, 'caps': caps}, S)
    rv = out.get('rev')
    lay3 = last_layout(c2, rv)
    check(lay3 is not None and not any('run' in x for sc in lay3['screens'] for x in sc['widgets']),
          'nothing to run without the grant: %r' % ((lay3 or {}).get('screens') or [{}])[0].get('widgets'))
    n4 = len(LOG)
    c2.push_gateway('screen_press', {'screen': 'home', 'widget': 'led', 'run': lid, 'rev': rv, 'held_ms': 700})
    check(until(lambda: any('screen home, %s refused' % lid in x for x in LOG[n4:]), 10) and
          not any(x.endswith(' ran') for x in LOG[n4:]), 'a tap without the grant runs nothing: %r' % LOG[n4:])
    caps['switch'] = {'on': True, 'all': True, 'targets': [], 'hold': False}
    code, out = call('/api/esp', {'action': 'ps_set', 'id': C2, 'screens': screens, 'caps': caps}, S)
    check(code == 200, 'the grant back')

    node_path = subprocess.run(['npm', 'root', '-g'], capture_output=True, text=True).stdout.strip()
    if not node_path or not (Path(node_path) / 'playwright').exists() or not shutil.which('php'):
        print('(the page left out: no playwright or php)')
    else:
        print('the page')
        PASSWORD = 'owner pass 12'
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
            shots = os.environ.get('SHOTS') or str(W / 'shots')
            got = subprocess.run(['node', str(HERE / 'test' / 'review595_core2_screens_ui.js')], capture_output=True, text=True,
                                 timeout=600, cwd=str(W), stdin=subprocess.DEVNULL,
                                 env=dict(os.environ, NODE_PATH=node_path, H_CFG=json.dumps({
                                     'base': 'http://127.0.0.1:%d' % PHP_PORT, 'shots': shots, 'c2': C2, 'pi': PI, 'old': OLD,
                                     'password': PASSWORD})))
            try:
                res = json.loads((got.stdout.strip().splitlines() or ['{}'])[-1])
            except ValueError:
                res = {'bad': ['the page script: ' + (got.stdout + got.stderr)[-1500:]]}
            for b_ in res.get('bad') or []:
                check(False, 'page: ' + b_)
            check(res.get('checked', 0) >= 10, 'the page checked too little: %r' % res.get('checked'))
            rvn = d.esp_row(C2).get('pscreens_rev')
            lay4 = last_layout(c2, rvn)
            w4 = {x['id']: x for x in ((lay4 or {}).get('screens') or [{}])[0].get('widgets') or []}
            check(w4.get('led', {}).get('at') == [0, 3, 3, 2] and w4['led'].get('run') == lid and 'gws' not in w4,
                  'the page\'s edit pushed to the Core2, still running its item: %r' % w4.get('led'))
            print('  %d page checks; screenshots in %s' % (res.get('checked', 0), shots))
        finally:
            php.terminate()
finally:
    for g, _p, _n in GWS:
        try:
            g.stop()
        except Exception:                                   # noqa: BLE001
            pass
    d.stop() if hasattr(d, 'stop') else None
    api.stop() if hasattr(api, 'stop') else None

print()
if bad:
    print('%d failed' % len(bad))
    sys.exit(1)
print('all good')
