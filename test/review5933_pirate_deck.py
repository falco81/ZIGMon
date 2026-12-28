#!/usr/bin/env python3
"""(gateway 1.15.3, ZIGMon 5.93.3) The deck run from the Pirate Audio HAT's buttons, on the Raspberry Pi program with a
fake HAT (ZGW_PI_FAKE):

  * a layout (POST /api/m/deck/x/layout, as ZIGMon's push) whose only tile is a reading ("ro": shows only): the deck
    screen draws it, X finds nothing to stop on (cursor -1), Y runs nothing - no press counted, no deck_press sent -
    and the display says so ("Nothing to run: only readings");
  * a reading and a plug: the cursor stands on the plug (the reading passed by), Y sends it (one press, the event
    deck_press with the plug's id), the display says "Sent", then the plug's new state when it comes back (x/state);
  * a press on a "ro" tile is refused by the deck itself, X held goes back;
  * GET /api/m/deck/x/layout gives the layout back with each tile's ro (the gateway's Deck page), and the page draws
    the tiles, "shows only" on the reading (test/review5933_pirate_deck.js).

    python3 test/review5933_pirate_deck.py < /dev/null

Port 20535 (the gateway). Every name is made up.
"""
import http.cookiejar
import json
import os
import ssl
import subprocess
import sys
import tempfile
import threading
import time
import urllib.request
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent
W = Path(tempfile.mkdtemp(prefix='zigmon-pdeck-'))
GW = 20535
SHOTS = os.environ.get('SHOTS') or str(W / 'shots')
bad = []


def check(ok, what):
    if not ok:
        bad.append(what)
        print('  FAILED: ' + what)
    return ok


def until(fn, secs=10.0, step=0.1):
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


r = subprocess.run(['bash', str(HERE / 'esp32' / 'linux' / 'build.sh')], capture_output=True, text=True,
                   env=dict(os.environ, OUT=str(Path(os.environ.get('TMPDIR', '/tmp')) / 'zigmon-gw-linux-test')))
if not check(r.returncode == 0, 'build: ' + (r.stdout + r.stderr)[-1500:]):
    sys.exit(1)
BIN = r.stdout.strip().splitlines()[-1]
fake = W / 'hat'
fake.mkdir()
(fake / 'asound-cards').write_text(' 0 [sndrpihifiberry]: RPi-simple - snd_rpi_hifiberry_dac\n')
(fake / 'buttons').write_text('')
(W / 'sink').mkdir()
env = dict(os.environ, ZGW_DATA=str(W / 'gw'), ZGW_HTTPS_PORT=str(GW), ZGW_HTTP_PORT='0', ZGW_ACT_LED=str(W / 'noled'),
           ZGW_PI_FAKE=str(fake), ZGW_AUDIO_SINK=str(W / 'sink'))
proc = subprocess.Popen([BIN], stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, env=env)
OUT = []
threading.Thread(target=lambda: [OUT.append(l.decode(errors='replace')) for l in proc.stdout], daemon=True).start()


def out():
    return ''.join(OUT)


ctx = ssl.create_default_context()
ctx.check_hostname = False
ctx.verify_mode = ssl.CERT_NONE
op = urllib.request.build_opener(urllib.request.HTTPSHandler(context=ctx), urllib.request.HTTPCookieProcessor(http.cookiejar.CookieJar()))
CSRF = ['x']


def web(path, body=None):
    q = urllib.request.Request('https://127.0.0.1:%d/api%s' % (GW, path), data=None if body is None else json.dumps(body).encode(),
                               headers={'Content-Type': 'application/json', 'X-Gw-Csrf': CSRF[0]}, method='GET' if body is None else 'POST')
    try:
        with op.open(q, timeout=20) as x:
            return x.status, json.loads(x.read() or b'{}')
    except urllib.error.HTTPError as e:
        return e.code, json.loads(e.read() or b'{}')


def press(*lines, gap=0.08):
    for ln in lines:
        with open(fake / 'buttons', 'a') as f:
            f.write(ln + '\n')
        time.sleep(gap)


def st():
    return web('/m/pirateaudio/x/status')[1]


def presses():
    return web('/m/deck/x/layout')[1].get('presses')


READING = {'id': 'made-up:reading', 'label': 'Shed temperature', 'icon': 'thermo', 'state': 'unknown', 'value': '12.5 C', 'ro': True}
PLUG = {'id': 'made-up:plug', 'label': 'Shed plug', 'icon': 'plug', 'state': 'off', 'value': '', 'hold': False}

try:
    check(until(lambda: 'ZIGMon Gateway CLI' in out(), 15), 'no start: ' + out()[-500:])
    code, s = web('/setup', {'password': 'admin pass 12'})
    CSRF[0] = s.get('csrf') or 'x'
    # (5.94) a clean flash starts with every module off: the HAT's switched on first
    code, _ = web('/m/pirateaudio/enabled', {'enabled': True})
    check(code == 200, 'the Pirate Audio module on: %s' % code)
    code, _ = web('/m/deck/enabled', {'enabled': True})
    check(code == 200, 'the deck module on: %s' % code)
    # only the deck among the HAT's screens: A / B stay on it
    web('/m/pirateaudio/settings', {'screens': 'deck', 'dark_after_s': 0, 'night_from': 0, 'night_to': 0, 'off_in_silent': False, 'rotate_s': 0})
    code, L = web('/m/deck/x/layout')
    check(code == 200 and L.get('have') is False and L.get('pages') == [], 'nothing laid out yet: %s %r' % (code, L))

    print('one reading only')
    code, r = web('/m/deck/x/layout', {'rev': 7, 'pages': [{'name': 'Shed', 'cols': 1, 'rows': 1, 'tiles': [READING]}]})
    check(code == 200 and r.get('rev') == 7, 'the layout taken: %s %r' % (code, r))
    code, L = web('/m/deck/x/layout')
    t = ((L.get('pages') or [{}])[0].get('tiles') or [{}])[0]
    check(L.get('have') is True and L.get('rev') == 7 and t.get('ro') is True and t.get('label') == 'Shed temperature'
          and t.get('value') == '12.5 C', 'read back with ro: %r' % L)
    check(until(lambda: st().get('page') == 'deck', 5), 'the deck screen shows: %r' % st().get('page'))
    check(until(lambda: st().get('cursor') == -1, 5), 'no cursor on a reading: %r' % st().get('cursor'))
    p0 = presses()
    press('x 1', 'x 0')
    press('y 1', 'y 0')
    check(until(lambda: st().get('last_run') == 'nothing', 5), 'Y ran nothing: %r' % st())
    check('only readings' in (st().get('toast') or '') or 'reading' in (st().get('toast') or ''),
          'the display says why: %r' % st().get('toast'))
    time.sleep(0.5)
    check(presses() == p0, 'no press counted: %r -> %r' % (p0, presses()))
    check('deck_press' not in out(), 'nothing sent to ZIGMon')

    print('a reading and a plug')
    web('/m/deck/x/layout', {'rev': 8, 'pages': [{'name': 'Shed', 'cols': 2, 'rows': 1, 'tiles': [READING, PLUG]}]})
    check(until(lambda: st().get('cursor') == 1, 5), 'the cursor on the plug, the reading passed by: %r' % st().get('cursor'))
    press('x 1', 'x 0')
    time.sleep(0.3)
    check(st().get('cursor') == 1, 'X stays on the only tile that runs: %r' % st().get('cursor'))
    p0 = presses()
    press('y 1', 'y 0')
    check(until(lambda: st().get('last_run') == 'sent', 5), 'Y sent it: %r' % st())
    check(until(lambda: presses() == p0 + 1, 5), 'one press counted: %r -> %r' % (p0, presses()))
    check(st().get('toast') == 'Sent', 'the display says Sent: %r' % st().get('toast'))
    code, _ = web('/m/deck/x/state', {'tiles': [{'id': 'made-up:plug', 'state': 'on'}]})
    check(until(lambda: 'Shed plug: on' in (st().get('toast') or ''), 5), 'then the new state: %r' % st().get('toast'))

    print('X held goes back')
    PLUG2 = dict(PLUG, id='made-up:plug2', label='Shed light')
    web('/m/deck/x/layout', {'rev': 9, 'pages': [{'name': 'Shed', 'cols': 3, 'rows': 1, 'tiles': [PLUG, READING, PLUG2]}]})
    # the cursor stood on tile 1, now the reading: it moves on to the light (tile 2)
    check(until(lambda: st().get('cursor') == 2, 5), 'kept, past the reading: the light: %r' % st().get('cursor'))
    press('x 1', 'x 0')
    check(until(lambda: st().get('cursor') == 0, 3), 'X: round to the plug: %r' % st().get('cursor'))
    press('x 1', gap=1.0)
    press('x 0')
    check(until(lambda: st().get('cursor') == 2, 3), 'X held: back to the light, past the reading: %r' % st().get('cursor'))
    p0 = presses()
    web('/m/deck/x/layout', {'rev': 10, 'pages': [{'name': 'Shed', 'cols': 1, 'rows': 1, 'tiles': [READING]}]})
    code, r = web('/m/deck/x/state', {'tiles': [{'id': 'made-up:reading', 'ro': True}]})
    check(code == 200, 'ro in a state update taken: %s %r' % (code, r))

    print('(1.15.4) an empty slot and the tiles\' looks')
    GAP = {'id': '-'}
    NEON = dict(PLUG2, style='neon', accent='#a371f7')
    LIGHT = dict(PLUG, style='light')
    code, r = web('/m/deck/x/layout', {'rev': 11, 'pages': [{'name': 'Shed', 'cols': 3, 'rows': 1, 'tiles': [NEON, GAP, LIGHT]}]})
    check(code == 200 and r.get('rev') == 11, 'a layout with an empty slot taken: %s %r' % (code, r))
    code, L = web('/m/deck/x/layout')
    tl = ((L.get('pages') or [{}])[0].get('tiles') or [])
    check(len(tl) == 3 and tl[1].get('id') == '-' and tl[1].get('gap') is True and tl[1].get('ro') is True
          and tl[0].get('id') == 'made-up:plug2' and tl[2].get('id') == 'made-up:plug', 'the slot kept in place: %r' % tl)
    check(len(tl) == 3 and tl[0].get('style') == 'neon' and tl[0].get('accent') == '#a371f7' and tl[2].get('style') == 'light'
          and 'accent' not in tl[2], 'the looks read back: %r' % tl)
    check(until(lambda: st().get('cursor') in (0, 2), 5), 'the cursor on a tile: %r' % st().get('cursor'))
    seen = set()
    for _ in range(4):
        press('x 1', 'x 0')
        time.sleep(0.25)
        seen.add(st().get('cursor'))
    check(seen == {0, 2}, 'X goes round the two tiles, never the empty slot: %r' % seen)
    web('/m/deck/x/layout', {'rev': 12, 'pages': [{'name': 'Shed', 'cols': 2, 'rows': 1, 'tiles': [GAP, dict(GAP)]}]})
    check(until(lambda: st().get('cursor') == -1, 5), 'a page of empty slots: no cursor: %r' % st().get('cursor'))
    p0 = presses()
    press('y 1', 'y 0')
    check(until(lambda: st().get('last_run') == 'nothing', 5), 'Y on it ran nothing: %r' % st())
    check('No tiles' in (st().get('toast') or ''), 'and says there are no tiles: %r' % st().get('toast'))
    time.sleep(0.4)
    check(presses() == p0, 'no press counted on an empty slot: %r -> %r' % (p0, presses()))
    code, r = web('/m/deck/x/layout', {'rev': 13, 'pages': [{'name': 'Shed', 'cols': 2, 'rows': 1,
                                                              'tiles': [dict(PLUG, style='sparkly', accent='blue'), GAP]}]})
    code, L = web('/m/deck/x/layout')
    t0 = ((L.get('pages') or [{}])[0].get('tiles') or [{}])[0]
    check(code == 200 and 'style' not in t0 and 'accent' not in t0, 'an unknown look is classic, a bad accent none: %r' % t0)
    # the page half below draws the reading alone (rev 10), as before
    web('/m/deck/x/layout', {'rev': 10, 'pages': [{'name': 'Shed', 'cols': 1, 'rows': 1, 'tiles': [READING]}]})

    print('the page')
    got = subprocess.run(['node', str(HERE / 'test' / 'review5933_pirate_deck.js')], capture_output=True, text=True, timeout=600,
                         env=dict(os.environ, H_CFG=json.dumps({'base': 'https://127.0.0.1:%d' % GW, 'password': 'admin pass 12', 'shots': SHOTS})))
    try:
        res = json.loads(got.stdout.strip().splitlines()[-1])
    except Exception:                                       # noqa: BLE001
        res = {'bad': ['the page test: ' + (got.stdout + got.stderr)[-1500:]], 'checked': 0}
    for x in res.get('bad', []):
        check(False, x)
    print('  page checks: %d' % res.get('checked', 0))
finally:
    proc.terminate()
    try:
        proc.wait(5)
    except Exception:                                       # noqa: BLE001
        proc.kill()

if bad:
    print(out()[-2000:])
    print('%d check(s) FAILED' % len(bad))
    sys.exit(1)
print('all good')
