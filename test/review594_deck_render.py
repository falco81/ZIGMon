#!/usr/bin/env python3
"""(esp32 PROTOCOL.md 25.4) A gateway's deck tiles drawn exactly as the Stream Deck plugin draws its keys - the daemon's
side, against fake gateways (test/mockesp.py): a Core2 and a Pi with firmware 1.15.5, a Core2 with 1.15.4.

  * the plugin's lists ZIGMon checks a tile's settings against are the plugin's own (web/deck-render.js), and the
    settings are kept by the plugin's rules: the Python port gives what the plugin's normalizeAction gives;
  * the three copies of the drawing agree (test/deck_render_parity.mjs: the plugin's source, the browser bundle, the
    helper) - every item, kind and look;
  * a slot keeps the key's action and settings; a slot of 5.93.6 (style / accent / label) still works;
  * each tile's picture goes to a 1.15.5 gateway after its layout (POST m/deck/image): at the screen's tile size, in
    pieces under the ESP32's 8 KB body, packed where that is smaller, and the pixels are the helper's drawing of the key;
    the Pi's HAT gets its own sizes (at most 3 x 3); a 1.15.4 gateway gets none;
  * a press that changes the state: the tile drawn and sent again; nothing sent when nothing changed;
  * without Node.js: no pictures, those sent cleared (the gateway's live drawing back), the editor told why;
  * all of it in ZIGMon's log at debug.

    TMPDIR=/tmp/claude-0/esptmp python3 test/review594_deck_render.py < /dev/null

Needs Node.js 18+ and streamdeck/out (cd streamdeck && npx tsc -p tsconfig.test.json). Fails before the deck tile
pictures (no deck_clean_tile, no m/deck/image). Ports 25940 (the API), 25941-25943 (the fake gateways). Names made up.
"""
import base64
import json
import os
import shutil
import struct
import subprocess
import sys
import tempfile
import time
import urllib.error
import urllib.request
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(HERE / 'test'))
W = Path(tempfile.mkdtemp(prefix='zigmon-deckimg-'))
API_PORT, GW1_PORT, GW2_PORT, GW3_PORT = 25940, 25941, 25942, 25943
GW1, GW2, GW3 = 'd0d0d0d0d0d1', 'd0d0d0d0d0d2', 'd0d0d0d0d0d3'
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

NODE = shutil.which('node')
check(bool(NODE), 'Node.js is here (the tile drawing needs it)')

print('the plugin\'s lists and rules')
dump = subprocess.run([NODE, '-e', r'''
const vm=require("vm"),fs=require("fs");const c={console,TextDecoder,TextEncoder,atob,crypto:globalThis.crypto,URL};vm.createContext(c);
vm.runInContext(fs.readFileSync(process.argv[1],"utf8")+";this.Z=ZigmonDeckRender;",c);const Z=c.Z;
console.log(JSON.stringify({themes:Z.THEME_IDS,accents:Object.fromEntries(Object.entries(Z.ACCENTS).map(([k,v])=>[k,v.colour])),
glyphs:Z.GLYPHS.map(g=>g.id),kinds:Z.ACTION_KINDS,sizes:Z.SIZE_KEYS,tile:Z.TILE_KEYS,heat:Z.HEAT_LOOKS.length,spans:Z.SPANS,
pd:Z.POWER_DECIMALS,pu:Z.POWER_UNITS,pk:Z.POWER_KWS,sms:Z.SMS_MODES,scene:Z.SCENE_STATES,fits:Z.NAME_FITS,most:Z.LABEL_MOST}));''',
                       str(HERE / 'web' / 'deck-render.js')], capture_output=True, text=True, timeout=60)
P = json.loads(dump.stdout or '{}')
check(list(zigmon.DECK_THEME_IDS) == P.get('themes') and len(P.get('themes') or []) == 60, 'the 60 looks: %d' % len(P.get('themes') or []))
check(zigmon.DECK_ACCENTS == P.get('accents'), 'the named colours')
check(list(zigmon.DECK_GLYPHS) == P.get('glyphs'), 'the icons')
check(list(zigmon.DECK_ACTION_KINDS) == P.get('kinds'), 'the actions')
check(list(zigmon.DECK_SIZE_KEYS) == P.get('sizes'), 'the size rows')
check(list(zigmon.DECK_TILE_KEYS) == P.get('tile'), 'what a tile keeps: %r' % (set(zigmon.DECK_TILE_KEYS) ^ set(P.get('tile') or [])))
check(zigmon.DECK_HEAT_LOOKS == P.get('heat') and list(zigmon.DECK_SPANS) == P.get('spans') and zigmon.DECK_LABEL_MOST == P.get('most'),
      'heating looks, spans, label length')
check([list(zigmon.DECK_ONE_OF[k]) for k in ('powerDecimals', 'powerUnit', 'powerKw', 'smsMode', 'sceneState', 'nameFit')]
      == [P.get(k) for k in ('pd', 'pu', 'pk', 'sms', 'scene', 'fits')], 'the choices of one of')

corpus = [
    {'theme': 'neon', 'press': 'toggle', 'label': ' x\u0007y\u202e z ', 'textBadge': 105, 'accent': 'red', 'accentOff': '#a1b2c3'},
    {'decimals': '2', 'warnBelow': True, 'critAbove': '1e3', 'heatLook': ' 7 ', 'span': 3600.0, 'minutes': 720.0},
    {'theme': 'classic', 'accent': '#12345', 'label': 'é' * 50, 'nameFit': 'wrap', 'showIcon': False, 'showGraph': 1},
    {'glyph': 'bulb', 'sizeIcon': 150, 'sizeBar': 100, 'textValue': 52, 'sceneState': 'control', 'sceneShow': 'x', 'thermoShow': 'mode'},
    {'decimals': -0.5, 'warnAbove': 'abc', 'critBelow': '0x10', 'powerUnit': 'hidden', 'powerKw': 'never', 'smsMode': 'status',
     'countdownFrame': False, 'heatLook': 21, 'minutes': 0, 'glyph': 'nope', 'accentBusy': 'white'},
    {'label': '\u00a0\u2003 a \t b\u2028', 'decimals': 3.4, 'warnBelow': ' 12 ', 'span': 7},
]
clean = subprocess.run([NODE, '-e', r'''
const vm=require("vm"),fs=require("fs");const c={console,TextDecoder,TextEncoder,atob,crypto:globalThis.crypto,URL};vm.createContext(c);
vm.runInContext(fs.readFileSync(process.argv[1],"utf8")+";this.Z=ZigmonDeckRender;",c);
console.log(JSON.stringify(JSON.parse(process.argv[2]).map(s=>c.Z.cleanSettings(s))));''', str(HERE / 'web' / 'deck-render.js'),
                        json.dumps(corpus)], capture_output=True, text=True, timeout=60)
want = json.loads(clean.stdout or '[]')
got = [zigmon.deck_clean_tile(x) for x in corpus]
for i, (g, w) in enumerate(zip(got, want)):
    check(json.dumps(g, sort_keys=True) == json.dumps(w, sort_keys=True), 'settings %d kept as the plugin keeps them: %r vs %r' % (i, g, w))

print('the three copies of the drawing')
built = (HERE / 'streamdeck' / 'out' / 'src' / 'render' / 'tile.js').exists()
check(built, 'the plugin\'s source built (streamdeck: npx tsc -p tsconfig.test.json)')
if built:
    par = subprocess.run([NODE, str(HERE / 'test' / 'deck_render_parity.mjs')], capture_output=True, text=True, timeout=900)
    check(par.stdout.startswith('parity ok') and int(par.stdout.split()[2]) > 10000,
          'the same SVG from the plugin, the browser bundle and the helper: %s %s' % (par.stdout.strip()[:300], par.stderr[-300:]))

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
core2 = mockesp.FakeGateway(GW1_PORT, name='Hall Core2', gw_id=GW1, fw='1.15.5', model='esp32', board='m5stack-core2').start()
pi = mockesp.FakeGateway(GW2_PORT, name='Shelf Pi', gw_id=GW2, fw='1.15.5', model='rpi', board='rpi-zero2w').start()
old = mockesp.FakeGateway(GW3_PORT, name='Old Core2', gw_id=GW3, fw='1.15.4', model='esp32', board='m5stack-core2').start()


def call(path, body=None, session=None):
    h = {'X-Zigmon-Token': d.token, 'Content-Type': 'application/json', 'X-Zigmon-Client': '192.168.41.10'}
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


def core2_px(cols, rows):
    return (320 - 6 * (cols + 1)) // cols, (208 - 6 * (rows - 1)) // rows


S = ''
try:
    d.account_add('owner', 'admin', 'owner pass 12', must_change=False, quiet=True)
    S = call('/api/auth/login', {'name': 'owner', 'password': 'owner pass 12'})[1].get('token') or ''
    check(bool(S), 'signed in')
    for gw, port, name in ((core2, GW1_PORT, 'Hall Core2'), (pi, GW2_PORT, 'Shelf Pi'), (old, GW3_PORT, 'Old Core2')):
        code, out = call('/api/esp', {'action': 'pair', 'address': '127.0.0.1:%d' % port, 'code': gw.new_code(),
                                      'fingerprint': gw.fingerprint, 'confirmed': True, 'name': name}, S)
        check(code == 200, 'pairing %s: %s' % (name, code))
        call('/api/esp', {'action': 'detect', 'id': gw.gw_id}, S)
    check(until(lambda: all(d._esp_rt_of(g).get('online') for g in (GW1, GW2, GW3)), 20), 'all online')
    check(until(lambda: any(e['id'] == 'led.status' for e in d.esp_used(d.esp_row(GW1))), 15), 'the Core2 described')
    code, v = call('/api/esp', {'action': 'deck_get', 'id': GW1}, S)
    led = next((it for it in v.get('catalog') or [] if it.get('cap') == 'switch' and 'Status LED' in (it.get('name') or '')
                and it['id'].startswith('esp:' + GW1) or (it.get('cap') == 'switch' and GW1 in it['id'])), None)
    led = led or next((it for it in v.get('catalog') or [] if it.get('cap') == 'switch'), None)
    check(led is not None and isinstance(led.get('deck'), dict) and led['deck'].get('id') == led['id'] and 'state' in led['deck'],
          'the editor gets each item as the plugin is sent it: %r' % (led or {}).get('deck'))
    rnd = v.get('render') or {}
    check(rnd.get('node') is True and rnd.get('gateway') is True and rnd.get('screen') == 'm5stack-core2'
          and rnd.get('sizes', {}).get('3x2') == list(core2_px(3, 2)), 'the editor told: Node here, the gateway takes pictures, its tile sizes: %r' % rnd)
    lid = (led or {}).get('id', 'x')
    reading = next((it for it in v.get('catalog') or [] if it['id'].startswith('read:') or it.get('kind') == 'reading'), None)
    caps = d.deck_default_caps()
    caps['switch'] = {'on': True, 'all': True, 'targets': [], 'hold': False}
    caps['view'] = {'on': True, 'all': True, 'targets': [], 'hold': False}
    look = {'id': lid, 'kind': 'control', 'theme': 'namebar', 'accent': 'teal', 'accentOff': '#334455', 'label': 'Hall light',
            'textName': 150, 'sizeIcon': 120, 'showRoom': False, 'nameFit': 'wrap', 'press': 'toggle', 'hold': True}
    pages = [{'name': 'Hall', 'cols': 3, 'rows': 2, 'tiles': [look, None, {'id': lid, 'style': 'neon', 'accent': '#ff8800'}]},
             {'name': 'Wide', 'cols': 4, 'rows': 1, 'tiles': [lid, None, None, {'id': lid, 'theme': 'huge'}]}]
    for gid in (GW1, GW2, GW3):
        code, out = call('/api/esp', {'action': 'deck_set', 'id': gid, 'caps': caps, 'pages': pages}, S)
        check(code == 200, 'laid out on %s: %s %r' % (gid, code, out))
    kept = (d.esp_row(GW1).get('deck_pages') or [{}])[0].get('tiles')
    check(kept and kept[0] == {'id': lid, 'kind': 'control', 'theme': 'namebar', 'accent': 'teal', 'accentOff': '#334455',
                               'label': 'Hall light', 'nameFit': 'wrap', 'showRoom': False, 'textName': 150, 'sizeIcon': 120,
                               'hold': True},
          'a slot keeps the key\'s action and settings (by the plugin\'s rules; (5.96.3) its press options, not "press"): %r' % (kept or [None])[0])
    check(kept and kept[2] == {'id': lid, 'theme': 'neon', 'accent': '#FF8800'}, 'a 5.93.6 slot (style, accent) is a key of that look: %r' % (kept or [0, 0, 0])[2])
    lay = until(lambda: core2.deck_layouts and core2.deck_layouts[-1], 10)
    t0 = ((lay or {}).get('pages') or [{}])[0].get('tiles') or []
    check(len(t0) == 3 and t0[0].get('label') == 'Hall light' and 'style' not in t0[0] and t0[0].get('accent') == '#39c5cf'
          and t0[2].get('style') == 'neon', 'the gateway\'s own drawing until the picture comes: label, its ten looks, the colour as #rrggbb: %r' % t0)

    print('the pictures')
    want_keys = {(0, 0), (0, 2), (1, 0), (1, 3)}
    check(until(lambda: set(core2.deck_images) == want_keys, 30), 'the Core2 has a picture of every tile laid out: %r' % sorted(core2.deck_images))
    sz = {k: (v['w'], v['h']) for k, v in core2.deck_images.items()}
    check(sz.get((0, 0)) == core2_px(3, 2) and sz.get((1, 3)) == core2_px(4, 1), 'at the screen\'s tile sizes: %r' % sz)
    check(all(len(json.dumps(c)) < 8192 for c in core2.deck_image_calls), 'every piece under the ESP32\'s 8 KB body: %d' % max(len(json.dumps(c)) for c in core2.deck_image_calls))
    check(any(c.get('fmt') == 'rgb565le-rle' for c in core2.deck_image_calls), 'packed where that is smaller')
    check(until(lambda: set(pi.deck_images) == {(0, 0), (0, 2), (1, 0)}, 30), 'the Pi: every tile its HAT shows (a 4th column is not): %r' % sorted(pi.deck_images))
    psz = {k: (v['w'], v['h']) for k, v in pi.deck_images.items()}
    check(psz.get((0, 0)) == ((224 - 12) // 3, (176 - 6) // 2) and psz.get((1, 0)) == ((224 - 12) // 3, 176), 'the HAT\'s tile sizes: %r' % psz)
    time.sleep(1.0)
    check(not old.deck_image_calls, 'nothing to a 1.15.4 gateway (it draws its own tiles)')
    # the pixels are the plugin's key, as the helper draws it
    jobs = {(j['page'], j['tile']): j for j in d.esp_deck_jobs(d.esp_row(GW1))}
    j = jobs.get((0, 0))
    pic = d.deck_render().render(j['in'], j['w'], j['h'], '#0d1117') if j else None
    check(bool(pic) and pic['px'] == core2.deck_images[(0, 0)]['px'], 'the Core2\'s pixels are the helper\'s drawing of the key')
    check(j is not None and j['in']['kind'] == 'control' and j['in']['settings'].get('theme') == 'namebar' and j['in']['item']['id'] == lid,
          'drawn from the item as the plugin gets it, as a Control key in its look')
    svg = d.deck_render().ask({'op': 'svg', 'tile': j['in']})['svg'] if j else ''
    check('>Hall<' in svg and '>light<' in svg and svg.startswith('<svg'), 'the key says the label, on two lines (Long names: Two lines): %s'
          % [x for x in svg.split('>') if 'Hall' in x or 'light' in x][:3])
    px = struct.unpack('<%dH' % (j['w'] * j['h']), core2.deck_images[(0, 0)]['px'])
    check(px[0] == ((0x0d & 0xF8) << 8 | (0x11 & 0xFC) << 3 | 0x17 >> 3), 'outside the square key: the screen\'s background')
    check(len(set(px)) > 20, 'a real picture (%d colours)' % len(set(px)))
    check(until(lambda: any('drawn as its Stream Deck key and sent' in x and x.startswith('debug') for x in LOG), 5),
          'the pictures in the log at debug: %r' % [x for x in LOG if 'tile' in x][-2:])

    print('a change: drawn and sent again; no change: nothing')
    n_calls = len(core2.deck_image_calls)
    time.sleep(4.0)
    check(len(core2.deck_image_calls) == n_calls, 'nothing sent again while nothing changed (%d -> %d)' % (n_calls, len(core2.deck_image_calls)))
    img_before = core2.deck_images[(0, 0)]['img']
    before = core2.states['led.status'].get('value')
    core2.push_gateway('deck_press', {'tile': lid, 'rev': lay.get('rev')})
    check(until(lambda: core2.states['led.status'].get('value') != before, 10), 'the press ran')
    check(until(lambda: core2.deck_images.get((0, 0), {}).get('img', 0) > img_before, 20), 'the tile drawn and sent again with its new state')
    check(until(lambda: core2.deck_images[(0, 0)]['px'] != pic['px'], 5), 'a different picture (lit / unlit)')

    print('without Node.js')
    d.__dict__['_deck_render'] = zigmon.DeckRender(node=str(W / 'no-node-here'))
    d._esp_deck_img_kick()
    core2.states['led.status']['value'] = not core2.states['led.status'].get('value')
    check(until(lambda: not core2.deck_images, 20), 'the pictures cleared: the gateway draws its live tiles itself: %r' % sorted(core2.deck_images))
    code, v = call('/api/esp', {'action': 'deck_get', 'id': GW1}, S)
    check((v.get('render') or {}).get('node') is False and 'Node.js' in (v.get('render') or {}).get('why', ''),
          'the editor told why: %r' % v.get('render'))
    check(any('drawn its own way' in x for x in LOG), 'said in the log')
    page = (HERE / 'web' / 'index.php').read_text()
    check('Install Node.js to draw tiles exactly like the Stream Deck' in page, 'the Deck tab says to install Node.js')
    import hashlib
    h = hashlib.sha256((HERE / 'web' / 'deck-render.js').read_bytes()).hexdigest()[:12]
    check("var DECK_RENDER_JS = 'deck-render.js?v=%s';" % h in page, 'the page loads this deck-render.js (its cache key, tools/deckrender-vendor.sh --bundle)')
    check('DeckRender' in (HERE / 'install.sh').read_text() or 'install_deck_render' in (HERE / 'install.sh').read_text(),
          'install.sh puts the drawing in place')
finally:
    for g in (core2, pi, old):
        try:
            g.stop()
        except Exception:                                   # noqa: BLE001
            pass
    try:
        d.deck_render().close()
    except Exception:                                       # noqa: BLE001
        pass
    d.stop() if hasattr(d, 'stop') else None
    api.stop() if hasattr(api, 'stop') else None

print()
if bad:
    print('%d failed' % len(bad))
    sys.exit(1)
print('all good')
