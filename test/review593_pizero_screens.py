#!/usr/bin/env python3
"""(5.93, esp32 PROTOCOL.md 26) The screens ZIGMon lays out for a Raspberry Pi's Pirate Audio display - the daemon's side,
against a fake Pi (test/mockesp.py board rpi-zero2w): checked one by one, kept, pushed with their data (items of the deck's
catalogue under the deck's grants, the gateways, the alerts, text / QR / clocks / countdowns), each screen's values at
its refresh, X / Y run with the grants, never pushed to a gateway that is not a Pi. Adapted from review592_core2_deck:
(5.92, esp32 PROTOCOL.md 25) The deck of an M5Stack Core2 - the daemon's side, against a fake Core2 (test/mockesp.py
board 'm5stack-core2') and a fake ESP32-S3:

  * the pages are checked one by one: a grid out of 1-4 x 1-3, more tiles than the grid, an item not in the catalogue
    refused in words; kept with a new revision, the grants checked as a Stream Deck's;
  * the layout is pushed to the Core2 (POST m/deck/layout): its revision, its pages, each tile's label, icon and state
    from the Stream Deck's catalogue; a tile its grants do not show left off; never to a gateway that is not a Core2;
  * a press (the gateway event deck_press) runs the item as a Stream Deck key with the gateway's grants - the switch
    flips on the gateway; refused without the grant (nothing runs); a tile not on its deck refused;
  * the tile's new state goes back (POST m/deck/state, only what changed).

    TMPDIR=/tmp/claude-0/esptmp python3 test/review592_core2_deck.py < /dev/null

Fails before 5.92 (no deck_get / deck_set). Ports 25920 (the API), 25921 / 25922 (the fake gateways). Names made up.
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
W = Path(tempfile.mkdtemp(prefix='zigmon-ps-'))
API_PORT, GW1_PORT, GW2_PORT, PHP_PORT = 25930, 25931, 25932, 25936
GW1, GW2 = 'c0c0c0c0c0d1', 'c0c0c0c0c0d2'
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
pi = mockesp.FakeGateway(GW1_PORT, name='Desk Pi', gw_id=GW1, fw='1.14.0', model='linux', board='rpi-zero2w').start()
s3 = mockesp.FakeGateway(GW2_PORT, name='Plain S3', gw_id=GW2, fw='1.14.0').start()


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


S = ''
try:
    d.account_add('owner', 'admin', 'owner pass 12', must_change=False, quiet=True)
    S = call('/api/auth/login', {'name': 'owner', 'password': 'owner pass 12'})[1].get('token') or ''
    check(bool(S), 'signed in')
    for gw, port, name in ((pi, GW1_PORT, 'Desk Pi'), (s3, GW2_PORT, 'Plain S3')):
        code, out = call('/api/esp', {'action': 'pair', 'address': '127.0.0.1:%d' % port, 'code': gw.new_code(),
                                      'fingerprint': gw.fingerprint, 'confirmed': True, 'name': name}, S)
        check(code == 200, 'pairing %s: %s' % (name, code))
        call('/api/esp', {'action': 'detect', 'id': gw.gw_id}, S)
    check(until(lambda: d._esp_rt_of(GW1).get('online') and d._esp_rt_of(GW2).get('online'), 15), 'both online')
    check(until(lambda: any(e['id'] == 'led.status' for e in d.esp_used(d.esp_row(GW1))), 15), 'the Pi described')

    print('the catalogue and the checks')
    code, v = call('/api/esp', {'action': 'ps_get', 'id': GW1}, S)
    check(code == 200 and v.get('board') is True and v.get('screens') == [] and v.get('rev') == 0
          and 'gauge' in (v.get('types') or []), 'ps_get: %s %r' % (code, {k: v.get(k) for k in ('board', 'screens', 'rev', 'types')}))
    check(call('/api/esp', {'action': 'ps_get', 'id': GW2}, S)[1].get('board') is False, 'the S3 has no Pirate display')
    led = next((it for it in v.get('catalog') or [] if it.get('cap') == 'switch' and 'Status LED' in (it.get('name') or '')), None)
    check(led is not None, 'the Pi\'s own Status LED is in the catalogue')
    lid = (led or {}).get('id', 'x')
    W1 = {'id': 'a', 'type': 'value', 'at': [0, 0, 6, 2], 'item': lid}
    for screens, words in (([{'id': 'e', 'widgets': [dict(W1, at=[4, 0, 3, 1])]}], 'grid'),
                           ([{'id': 'e', 'widgets': [dict(W1, type='pie')]}], 'no widget'),
                           ([{'id': 'e', 'widgets': [dict(W1, item='no:such')]}], 'choose its item'),
                           ([{'id': 'e'}, {'id': 'e'}], 'each once'),
                           ([{'id': 'e', 'when': {'from': '7:00', 'to': '22:00'}}], 'HH:MM'),
                           ([{'id': 'e', 'x': {'run': 'no:such'}}], 'not in the catalogue'),
                           ([{'id': 'e', 'widgets': [{'id': 'q', 'type': 'qr', 'at': [0, 0, 2, 2], 'modules': 21, 'bits': 'ff'}]}], 'QR'),
                           ([{'id': 's%d' % i} for i in range(25)], 'at most 24')):
        code, out = call('/api/esp', {'action': 'ps_set', 'id': GW1, 'screens': screens}, S)
        check(code == 400 and words in (out.get('error') or ''), 'refused (%s): %s %r' % (words, code, out))
    # (5.93.0) more than the gateway's 64 KB request body takes (the page's own call may still be under ZIGMon's 64 KB:
    # the gateway's copy carries every value too): refused in words, not failing at every push
    big = [{'id': 's%d' % i, 'widgets': [{'id': 'q%d' % k, 'type': 'qr', 'at': [k % 6, k // 6, 1, 1], 'modules': 57,
                                          'bits': 'ab' * ((57 * 57 + 7) // 8)} for k in range(8)]} for i in range(24)]
    try:
        d.esp_ps_set(GW1, big, None, 'the test')
        check(False, 'screens over 60 KB for the gateway were taken')
    except ValueError as e:
        check('at most 60 KB' in str(e), 'the words: %s' % e)
    check(not d.esp_row(GW1).get('pscreens'), 'nothing kept after the refusals')

    print('kept and pushed with their data')
    caps = d.deck_default_caps()
    caps['switch'] = {'on': True, 'all': True, 'targets': [], 'hold': False}
    screens = [
        {'id': 'home', 'name': 'Domů', 'refresh_s': 2, 'y': {'run': lid, 'label': 'LED'},
         'widgets': [{'id': 'led', 'type': 'value', 'at': [0, 0, 6, 2], 'item': lid, 'label': 'Status LED'},
                     {'id': 'gws', 'type': 'gateways', 'at': [0, 2, 6, 2]},
                     {'id': 'al', 'type': 'alerts', 'at': [0, 4, 3, 2]},
                     {'id': 'ck', 'type': 'clock', 'at': [3, 4, 3, 2], 'tz_min': 60, 'label': 'Praha'}]},
        {'id': 'notes', 'name': 'Notes', 'when': {'from': '07:00', 'to': '22:00'},
         'widgets': [{'id': 't', 'type': 'text', 'at': [0, 0, 6, 3], 'text': 'Bins tonight'},
                     {'id': 'cd', 'type': 'countdown', 'at': [0, 3, 6, 3], 'until': 1900000000},
                     ]}]
    code, out = call('/api/esp', {'action': 'ps_set', 'id': GW1, 'screens': screens, 'caps': caps}, S)
    check(code == 200 and out.get('rev') == 1, 'kept: %s %r' % (code, out))
    lay = until(lambda: pi.ps_screens and pi.ps_screens[-1].get('rev') == 1 and pi.ps_screens[-1], 10)
    check(bool(lay) and [s['id'] for s in lay['screens']] == ['home', 'notes'] and lay['screens'][0]['name'] == 'Domů',
          'pushed: %r' % lay)
    w = {x['id']: x for x in ((lay or {}).get('screens') or [{}])[0].get('widgets') or []}
    check(w.get('led', {}).get('kind') == 'big' and w['led'].get('value') in ('on', 'off', '-') and w['led'].get('label') == 'Status LED',
          'the item\'s value: %r' % w.get('led'))
    names = [i['label'] for i in w.get('gws', {}).get('items') or []]
    check(w.get('gws', {}).get('kind') == 'list' and 'Desk Pi' in names and 'Plain S3' in names, 'the gateways: %r' % w.get('gws'))
    check(w.get('al', {}).get('items') == [{'label': 'No alerts', 'value': '', 'color': 'ok'}], 'the alerts: %r' % w.get('al'))
    check(w.get('ck', {}).get('kind') == 'clock' and w['ck'].get('tz_min') == 60, 'the clock: %r' % w.get('ck'))
    check(lay and lay['screens'][0].get('y') == {'run': lid, 'label': 'LED', 'hold': False}, 'Y runs the LED: %r' % (lay or {}).get('screens'))
    check(lay and lay['screens'][1].get('when') == {'from': '07:00', 'to': '22:00'}, 'shown 07:00-22:00')
    check(not s3.ps_screens, 'nothing pushed to the S3')

    print('values at each screen\'s refresh')
    d.raise_alert('Smoke in the kitchen')
    v1 = until(lambda: next((x for x in pi.ps_values for y in x['widgets'] if y['id'] == 'al' and y['items'][0]['label'].startswith('Smoke')), None), 12)
    check(v1 is not None, 'the alert in the next values: %r' % pi.ps_values[-1:])
    check(v1 and not any(y['id'] in ('t', 'cd', 'ck') for y in v1['widgets']), 'text, clock and countdown not sent again')

    print('X / Y')
    before = pi.states['led.status'].get('value')
    pi.push_gateway('pirate_press', {'screen': 'home', 'button': 'y', 'run': lid, 'rev': 1})
    check(until(lambda: pi.states['led.status'].get('value') != before, 10), 'Y flipped the LED: %r -> %r' % (before, pi.states['led.status'].get('value')))
    pi.push_gateway('pirate_press', {'screen': 'home', 'button': 'x', 'run': lid, 'rev': 1})
    check(until(lambda: any('that it does not have' in x for x in LOG), 5), 'X has nothing on that screen: refused')
    check(any('display screens - 2' in str(e.get('detail') or e.get('text') or '') for e in d.store.events(200)), 'the change is in the events')

    print('(5.93) an item that asks a hold: the button wants a hold, a short press is refused, a held one runs')
    caps['switch'] = {'on': True, 'all': True, 'targets': [], 'hold': True}
    code, out = call('/api/esp', {'action': 'ps_set', 'id': GW1, 'screens': screens, 'caps': caps}, S)
    rv = out.get('rev')
    lay2 = until(lambda: pi.ps_screens and pi.ps_screens[-1].get('rev') == rv and pi.ps_screens[-1], 10)
    check(lay2 and lay2['screens'][0].get('y', {}).get('hold') is True, 'Y asks a hold: %r' % ((lay2 or {}).get('screens') or [{}])[0].get('y'))
    n0 = len(LOG)
    pi.push_gateway('pirate_press', {'screen': 'home', 'button': 'y', 'run': lid, 'rev': rv})
    check(until(lambda: any('Hold the key to confirm' in x for x in LOG[n0:]), 10) and
          not any('asked by Stream Deck' in x for x in LOG[n0:]), 'a short press ran an item that asks a hold: %r' % LOG[n0:])
    n1 = len(LOG)
    pi.push_gateway('pirate_press', {'screen': 'home', 'button': 'y', 'run': lid, 'rev': rv, 'held_ms': 700})
    check(until(lambda: any('asked by Stream Deck' in x for x in LOG[n1:]), 10), 'a held press did not run it: %r' % LOG[n1:])
    check(d.esp_deck_board({'board': 'rpi-zero2w'}) and d.esp_deck_board({'board': 'm5stack-core2'}) and
          not d.esp_deck_board({'board': 'generic'}), 'the Pi gets the deck\'s tiles too')

    print('(5.93.2) the looks, the new widgets, a screen of X / Y only, an older gateway')
    for wrong, words in (([{'id': 'e', 'widgets': [dict(W1, style='sparkly')]}], 'a look of'),
                           ([{'id': 'e', 'widgets': [dict(W1, accent='orange')]}], '#rrggbb'),
                           ([{'id': 'e', 'widgets': [dict(W1, decimals=5)]}], 'decimals 0-3')):
        code, out = call('/api/esp', {'action': 'ps_set', 'id': GW1, 'screens': wrong}, S)
        check(code == 400 and words in (out.get('error') or ''), 'refused (%s): %s %r' % (words, code, out))
    styled = [{'id': 'look', 'name': 'Looks', 'widgets': [
                  {'id': 'r', 'type': 'ring', 'at': [0, 0, 3, 3], 'item': lid, 'style': 'neon', 'accent': '#FFB020', 'min': 0, 'max': 1},
                  {'id': 'l', 'type': 'state', 'at': [3, 0, 3, 3], 'item': lid, 'style': 'glass'},
                  {'id': 'tr', 'type': 'trend', 'at': [0, 3, 6, 3], 'item': lid, 'style': 'split', 'decimals': 1}]},
              {'id': 'xy', 'name': 'Buttons', 'x': {'run': lid, 'label': 'LED'}}]
    code, out = call('/api/esp', {'action': 'ps_set', 'id': GW1, 'screens': styled, 'caps': caps}, S)
    check(code == 200, 'looks kept: %s %r' % (code, out))
    kept = d.esp_row(GW1).get('pscreens') or [{}]
    check(kept[0]['widgets'][0].get('style') == 'neon' and kept[0]['widgets'][0].get('accent') == '#ffb020'
          and kept[0]['widgets'][2].get('decimals') == 1, 'the look, accent and decimals kept: %r' % kept[0].get('widgets'))
    rt1 = d._esp_rt_of(GW1)
    row1 = d.esp_row(GW1)
    old_fw = (rt1.get('hello') or {}).get('fw')
    lay_old = d.esp_ps_layout(row1, rt1)
    kinds_old = [w['kind'] for w in lay_old['screens'][0]['widgets']]
    check(old_fw == '1.14.0' and kinds_old == ['gauge', 'big', 'spark'] and not any('style' in w for w in lay_old['screens'][0]['widgets']),
          'firmware %s gets the nearest kinds it has, no looks: %r' % (old_fw, lay_old['screens'][0]['widgets']))
    rt1['hello']['fw'] = '1.15.2'
    lay_new = d.esp_ps_layout(row1, rt1)
    ws_new = lay_new['screens'][0]['widgets']
    check([w['kind'] for w in ws_new] == ['ring', 'state', 'trend'] and ws_new[0].get('style') == 'neon'
          and ws_new[0].get('accent') == '#ffb020', 'firmware 1.15.2 gets ring, state, trend with their looks: %r' % ws_new)
    auto = lay_new['screens'][1]['widgets']
    check(len(auto) == 1 and auto[0]['id'] == '_x' and auto[0]['kind'] == 'state' and auto[0]['at'] == [0, 0, 6, 6]
          and auto[0].get('value') in ('on', 'off', '-'), 'a screen of X / Y only gets a lamp for its item: %r' % auto)
    check(d.esp_ps_view(GW1).get('styled') is True and 'neon' in d.esp_ps_view(GW1).get('styles'), 'the sheet hears the gateway draws looks')
    rt1['hello']['fw'] = old_fw
    code, out = call('/api/esp', {'action': 'ps_set', 'id': GW1, 'screens': screens, 'caps': caps}, S)
    rv = out.get('rev')
    check(code == 200, 'the first screens back: %s %r' % (code, out))
    check('Nothing on this screen yet' not in (HERE / 'web' / 'index.php').read_text(), 'the sheet never previews "Nothing on this screen yet"')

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
            got = subprocess.run(['node', str(HERE / 'test' / 'review593_pizero_screens_ui.js')], capture_output=True, text=True,
                                 timeout=600, cwd=str(W), stdin=subprocess.DEVNULL,
                                 env=dict(os.environ, NODE_PATH=node_path, H_CFG=json.dumps({
                                     'base': 'http://127.0.0.1:%d' % PHP_PORT, 'shots': shots, 'gw': GW1, 'password': PASSWORD})))
            try:
                res = json.loads((got.stdout.strip().splitlines() or ['{}'])[-1])
            except ValueError:
                res = {'bad': ['the page script: ' + (got.stdout + got.stderr)[-1500:]]}
            for b_ in res.get('bad') or []:
                check(False, 'page: ' + b_)
            check(res.get('checked', 0) >= 10, 'the page checked too little: %r' % res.get('checked'))
            print('  %d page checks; screenshots in %s' % (res.get('checked', 0), shots))
            lay2 = until(lambda: pi.ps_screens and pi.ps_screens[-1].get('rev') == (rv or 1) + 1 and pi.ps_screens[-1], 10)
            check(lay2 and any(w.get('text') == 'Feed the cat' for w in lay2['screens'][1]['widgets']), 'the page\'s edit pushed: %r' % (lay2 or {}).get('screens'))
            kept2 = d.esp_row(GW1).get('pscreens') or []
            ring = [w for sc in kept2 for w in sc.get('widgets') or [] if w.get('type') == 'ring']
            check(ring and ring[0].get('style') == 'neon' and ring[0].get('accent'), 'the page\'s ring with its look kept: %r' % ring)
            check(len(kept2) == 3 and len(kept2[2].get('widgets') or []) >= 2, 'the screen from a template kept: %r' % kept2[2:])
        finally:
            php.terminate()
finally:
    for g in (pi, s3):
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
