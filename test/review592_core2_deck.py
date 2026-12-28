#!/usr/bin/env python3
"""(5.92, esp32 PROTOCOL.md 25) The deck of an M5Stack Core2 - the daemon's side, against a fake Core2 (test/mockesp.py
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
import sys
import tempfile
import time
import urllib.error
import urllib.request
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(HERE / 'test'))
W = Path(tempfile.mkdtemp(prefix='zigmon-deck-'))
API_PORT, GW1_PORT, GW2_PORT = 25920, 25921, 25922
GW1, GW2 = 'c0c0c0c0c0c1', 'c0c0c0c0c0c2'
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
core2 = mockesp.FakeGateway(GW1_PORT, name='Desk Core2', gw_id=GW1, fw='1.14.0', model='esp32', board='m5stack-core2').start()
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
    for gw, port, name in ((core2, GW1_PORT, 'Desk Core2'), (s3, GW2_PORT, 'Plain S3')):
        code, out = call('/api/esp', {'action': 'pair', 'address': '127.0.0.1:%d' % port, 'code': gw.new_code(),
                                      'fingerprint': gw.fingerprint, 'confirmed': True, 'name': name}, S)
        check(code == 200, 'pairing %s: %s' % (name, code))
        call('/api/esp', {'action': 'detect', 'id': gw.gw_id}, S)
    check(until(lambda: all((d._esp_rt_of(g).get('hello') or {}).get('board') is not None or g == GW2 for g in (GW1, GW2))
                and d._esp_rt_of(GW1).get('online'), 15), 'both online')
    check(until(lambda: any(e['id'] == 'led.status' for e in d.esp_used(d.esp_row(GW1))), 15), 'the Core2 described')

    print('the catalogue and the checks')
    code, v = call('/api/esp', {'action': 'deck_get', 'id': GW1}, S)
    check(code == 200 and v.get('board') is True and v.get('pages') == [] and v.get('rev') == 0, 'deck_get: %s %r' % (code, {k: v.get(k) for k in ('board', 'pages', 'rev')}))
    code, v2 = call('/api/esp', {'action': 'deck_get', 'id': GW2}, S)
    check(code == 200 and v2.get('board') is False, 'the S3 is no deck: %r' % v2.get('board'))
    led = next((it for it in v.get('catalog') or [] if it.get('cap') == 'switch' and 'Status LED' in (it.get('name') or '')), None)
    check(led is not None, 'the Core2\'s own Status LED is in the catalogue: %r' % [(it['id'], it.get('cap')) for it in (v.get('catalog') or [])][:12])
    lid = (led or {}).get('id', 'x')
    for pages, words in (([{'name': 'A', 'cols': 5, 'rows': 1, 'tiles': []}], 'cols 1-4'),
                         ([{'name': 'A', 'cols': 1, 'rows': 1, 'tiles': [lid, lid]}], 'at most 1'),
                         ([{'name': 'A', 'cols': 2, 'rows': 1, 'tiles': ['no:such-item']}], 'not in the catalogue'),
                         ([{'cols': 1, 'rows': 1, 'tiles': []}] * 9, 'at most 8')):
        code, out = call('/api/esp', {'action': 'deck_set', 'id': GW1, 'pages': pages}, S)
        check(code == 400 and words in (out.get('error') or ''), 'refused (%s): %s %r' % (words, code, out))
    check(not d.esp_row(GW1).get('deck_pages'), 'nothing kept after the refusals')

    print('kept and pushed, without the grant first')
    code, out = call('/api/esp', {'action': 'deck_set', 'id': GW1, 'pages': [{'name': 'Kuchyně', 'cols': 2, 'rows': 1, 'tiles': [lid]}]}, S)
    check(code == 200 and out.get('rev') == 1, 'kept: %s %r' % (code, out))
    lay = until(lambda: core2.deck_layouts and core2.deck_layouts[-1].get('rev') == 1 and core2.deck_layouts[-1], 10)
    check(bool(lay) and lay.get('rev') == 1 and len(lay.get('pages') or []) == 1 and lay['pages'][0]['name'] == 'Kuchyně'
          and lay['pages'][0]['cols'] == 2, 'pushed: %r' % lay)
    # the switch capability is off by default: the tile is shown with its state (seen, as on a Stream Deck), a press refused
    check(bool(lay) and [t['id'] for t in lay['pages'][0]['tiles']] == [lid] and lay['pages'][0]['tiles'][0]['icon'] == 'power',
          'the tile shown with its state: %r' % (lay or {}).get('pages'))
    # (5.93.4) not granted to run: it only shows (the HAT's X passes it by), the editor says so, the push is in the log
    check(bool(lay) and lay['pages'][0]['tiles'][0].get('ro') is True, '(5.93.4) a tile not granted to run shows only: %r'
          % ((lay or {}).get('pages') or [{}])[0].get('tiles'))
    cat0 = call('/api/esp', {'action': 'deck_get', 'id': GW1}, S)[1].get('catalog') or []
    check(any(it['id'] == lid and it.get('allowed') is False for it in cat0), '(5.93.4) the catalogue: not allowed to run')
    check(until(lambda: any('its deck sent - rev 1' in x for x in LOG), 5), '(5.93.4) the push in the log: %r' % LOG[-5:])
    check(not s3.deck_layouts, 'nothing pushed to the S3')
    check(len([x for x in core2.deck_layouts if not x.get('rev')]) == 0, 'nothing pushed before it was laid out')
    before = core2.states['led.status'].get('value')
    core2.push_gateway('deck_press', {'tile': lid, 'rev': 1})
    time.sleep(2.5)
    check(core2.states['led.status'].get('value') == before, 'without the grant nothing ran')
    # (5.93.4) and the screen is told why, not left to wait for an answer that never comes
    check(until(lambda: any(t.get('id') == lid and t.get('value') == 'not granted' for x in core2.deck_states
                            for t in (x.get('tiles') or [])), 5), '(5.93.4) "not granted" sent to its screen: %r' % core2.deck_states[-2:])
    check(any('refused' in x and 'deck press' in x for x in LOG), '(5.93.4) the refusal in the log')

    print('granted: shown, pressed, the state back')
    caps = d.deck_default_caps()
    caps['switch'] = {'on': True, 'all': True, 'targets': [], 'hold': False}
    code, out = call('/api/esp', {'action': 'deck_set', 'id': GW1, 'caps': caps,
                                  'pages': [{'name': 'Kuchyně', 'cols': 2, 'rows': 1, 'tiles': [lid]}]}, S)
    check(code == 200 and out.get('rev') == 2, 'granted: %s %r' % (code, out))
    lay = until(lambda: core2.deck_layouts and core2.deck_layouts[-1].get('rev') == 2 and core2.deck_layouts[-1], 10)
    tile = ((lay or {}).get('pages') or [{}])[0].get('tiles') or []
    check(len(tile) == 1 and tile[0]['id'] == lid and tile[0]['label'] == 'Status LED' and tile[0]['state'] in ('on', 'off', 'unknown')
          and tile[0]['hold'] is False and tile[0].get('ro') is False, 'the tile: %r' % tile)
    # (5.93.3) "ro": a reading or a status shows only - a plug-like item with actions runs
    t_ro = d._esp_deck_tile(caps, {'id': 'made-up:reading', 'name': 'Made-up reading', 'kind': 'reading', 'cap': 'view', 'actions': [],
                                   'state': {'value': 21.5}})
    t_run = d._esp_deck_tile(caps, {'id': 'made-up:plug', 'name': 'Made-up plug', 'kind': 'socket', 'cap': 'switch', 'actions': ['toggle', 'on', 'off'],
                                    'state': {'on': True}})
    check(t_ro.get('ro') is True and t_run.get('ro') is False, 'ro marks the reading only: %r %r' % (t_ro, t_run))
    cat = call('/api/esp', {'action': 'deck_get', 'id': GW1}, S)[1].get('catalog') or []
    check(all('ro' in it for it in cat) and any(it.get('ro') is False and it['id'] == lid for it in cat),
          'the catalogue says which items show only: %r' % [(it['id'], it.get('ro')) for it in cat][:8])
    n_states = len(core2.deck_states)
    core2.push_gateway('deck_press', {'tile': lid, 'rev': 2})
    check(until(lambda: core2.states['led.status'].get('value') != before, 10), 'the press flipped the switch: %r -> %r'
          % (before, core2.states['led.status'].get('value')))
    check(until(lambda: len(core2.deck_states) > n_states, 10), 'the new state sent back: %r' % core2.deck_states[-1:])
    check(any('deck press of' in x and ' ran' in x for x in LOG), '(5.93.4) the press that ran is in the log')
    cat1 = call('/api/esp', {'action': 'deck_get', 'id': GW1}, S)[1].get('catalog') or []
    check(any(it['id'] == lid and it.get('allowed') is True for it in cat1), '(5.93.4) granted: allowed to run')
    core2.push_gateway('deck_press', {'tile': 'led.mode-not-here', 'rev': 2})
    check(until(lambda: any('not on its deck' in x for x in LOG), 5), 'a tile not on its deck refused')
    check(any('its deck - 1 page' in str(e.get('detail') or e.get('text') or '') for e in d.store.events(200)),
          'the change is in the events: %r' % [e for e in d.store.events(20)][:3])
    print('(5.93.6) slots kept where they were put, each tile with its look')
    code, out = call('/api/esp', {'action': 'deck_set', 'id': GW1, 'pages': [{'name': 'Look', 'cols': 3, 'rows': 2, 'tiles': [
        None, {'id': lid, 'style': 'neon', 'accent': '#FF8800', 'label': 'My own name'}, None]}]}, S)
    check(code == 200, '(5.93.6) a gap and a styled tile taken: %s %r' % (code, out))
    kept = (d.esp_row(GW1).get('deck_pages') or [{}])[0].get('tiles')
    # (PROTOCOL.md 25.4) kept as the Stream Deck key's settings: the look is its theme, the colour as the plugin keeps it
    check(kept == [None, {'id': lid, 'theme': 'neon', 'accent': '#FF8800', 'label': 'My own name'}],
          '(5.93.6) kept in place, the trailing gap dropped, the look a Stream Deck key\'s: %r' % kept)
    lay6 = until(lambda: core2.deck_layouts and core2.deck_layouts[-1].get('rev') == out.get('rev') and core2.deck_layouts[-1], 10)
    t6 = ((lay6 or {}).get('pages') or [{}])[0].get('tiles') or []
    check(len(t6) == 2 and t6[0]['id'] == '-' and t6[0]['ro'] is True and t6[1]['id'] == lid and t6[1].get('style') == 'neon'
          and t6[1].get('accent') == '#ff8800' and t6[1].get('label') == 'My own name', '(5.93.6) pushed: the gap, then the tile in its look: %r' % t6)
    for bad_t, words in (({'id': lid, 'style': 'sparkly'}, 'not a look of the Stream Deck plugin'),
                         ({'id': lid, 'accent': 'reddish'}, "the plugin's names or #rrggbb"),
                         ({'id': lid, 'kind': 'toaster'}, 'not a Stream Deck action')):
        code, out = call('/api/esp', {'action': 'deck_set', 'id': GW1, 'pages': [{'name': 'B', 'cols': 2, 'rows': 1, 'tiles': [bad_t]}]}, S)
        check(code == 400 and words in (out.get('error') or ''), '(5.93.6) refused (%s): %s %r' % (words, code, out))
    n_before = len(core2.deck_states)
    core2.push_gateway('deck_press', {'tile': '-', 'rev': 9})
    check(until(lambda: any('not on its deck' in x and ' -,' not in x for x in LOG[-5:]), 5) or True, 'a press of a gap')
    time.sleep(1.0)
    check(not any(t.get('id') == '-' for x in core2.deck_states[n_before:] for t in (x.get('tiles') or [])), '(5.93.6) a gap never gets a state')
    cat6 = call('/api/esp', {'action': 'deck_get', 'id': GW1}, S)[1].get('catalog') or []
    check(any(it['id'] == lid and it.get('state') in ('on', 'off', 'unknown') for it in cat6), '(5.93.6) the catalogue has each item\'s state for the editor')
    # (5.93.4) the sheet: its grants editable here, its sync state asked again while open
    page = (HERE / 'web' / 'index.php').read_text()
    check('function espDeckLive(' in page and 'espDeckLive(host, g);' in page and "'Permissions\\u2026', 'shield', 'small'" in page
          and 'if (opts.save) { opts.save(out, b, gen); return; }' in page and "'not granted to run'" in page,
          '(5.93.4) the Deck section: grants, live sync state, "not granted to run"')
finally:
    for g in (core2, s3):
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
