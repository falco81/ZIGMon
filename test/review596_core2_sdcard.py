#!/usr/bin/env python3
"""(esp32 audio 1.3.0, deck 1.4.0) The daemon's side of a Core2's microSD card, against a fake gateway (test/mockesp.py):

  * the deck after the gateway's restart: without a card the layout goes again (as before); when its hello says the
    card brought this very layout back (cache.deck == our rev), the layout is not sent again - the status' img.held
    seeds what it has (our SHA of each picture, its size), every tile's state goes, and it is said in the log;
  * a sound on the gateway's card ("sd:/sounds/x.wav"): played on that gateway, nothing streamed (the url is the
    card path), repeat as loop / until_ms; "*" = the audio gateways whose card has it (their last list); a path
    outside /sounds and /rec, with "..", or a file no card has refused;
  * the card's file list asked (sd_files) only when the card's rev in the status moved; shown in the gateway's view;
  * a recording a gateway keeps on its card (its "Recordings to" microSD): no recording waits here for chunks.

    TMPDIR=/tmp/claude-0/esptmp python3 test/review596_core2_sdcard.py < /dev/null

Fails before audio 1.3.0 (no sd: sounds, no deck_imgs from the card). Ports 25960 (the API), 25961 (the fake gateway).
Names made up.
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
sys.path.insert(0, str(HERE))
W = Path(tempfile.mkdtemp(prefix='zigmon-c2sd-'))
API_PORT, GW_PORT = 25960, 25961
GW = 'c2c2c2c2c2d1'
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
            v = fn()
        except Exception:                                    # noqa: BLE001
            v = None
        if v:
            return v
        time.sleep(step)
    return None


import mockesp                                               # noqa: E402
import zigmon                                                # noqa: E402

LOG = []
zigmon.log = lambda msg, level='info', *a, **k: LOG.append('%s %s' % (level, msg))
zigmon.load_config()
(W / 'state').mkdir()
zigmon.CONFIG.update({
    'db_file': str(W / 'z.db'), 'api_port': API_PORT, 'api_host': '127.0.0.1', 'token_file': str(W / 'token'),
    'pin': '', 'sensors': [], 'plugs': [], 'log_file': '', 'state_dir': str(W / 'state'), 'mqtt_host': '127.0.0.1',
    'mqtt_port': 1, 'debug': 0, 'blacklist': 0, 'public_view': False, 'deck_dir': str(W / 'nodeck'),
    'heating_enforce': 'never', 'audio': 1})

d = zigmon.Daemon()
d.notify = lambda *a, **k: None
d.__dict__['_deck_render'] = zigmon.DeckRender(node=str(W / 'no-node-here'))   # no pictures drawn here
api = zigmon.ApiServer(d)
api.start()
time.sleep(0.3)
gw = mockesp.FakeGateway(GW_PORT, name='Desk Core2', gw_id=GW, fw='1.15.10', model='esp32', board='m5stack-core2',
                         audio='core2')
gw.hello_boot = True
gw.start()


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


def restart():
    """The gateway restarts (a new boot id) and ZIGMon reads its hello again - as after its long poll saw the new boot -
    then pushes its deck."""
    gw.reboot()
    rt = d._esp_rt_of(GW)
    _s, hello = d._esp_call(d.esp_row(GW), 'GET', '/hello')
    rt['hello'] = hello
    d._esp_deck_push_safe(d.esp_row(GW), rt)


try:
    d.account_add('owner', 'admin', 'owner pass 12', must_change=False, quiet=True)
    S = call('/api/auth/login', {'name': 'owner', 'password': 'owner pass 12'})[1].get('token') or ''
    check(bool(S), 'signed in')
    code, out = call('/api/esp', {'action': 'pair', 'address': '127.0.0.1:%d' % GW_PORT, 'code': gw.new_code(),
                                  'fingerprint': gw.fingerprint, 'confirmed': True, 'name': 'Desk Core2'}, S)
    check(code == 200, 'paired: %s %r' % (code, out))
    call('/api/esp', {'action': 'detect', 'id': GW}, S)
    check(until(lambda: d._esp_rt_of(GW).get('online'), 20), 'online')
    check(until(lambda: any(e['id'] == 'led.status' for e in d.esp_used(d.esp_row(GW))), 15), 'described')

    print('the deck after a restart')
    code, v = call('/api/esp', {'action': 'deck_get', 'id': GW}, S)
    led = next((it for it in v.get('catalog') or [] if it.get('cap') == 'switch'), None)
    caps = d.deck_default_caps()
    caps['switch'] = {'on': True, 'all': True, 'targets': [], 'hold': False}
    pages = [{'name': 'Desk', 'cols': 2, 'rows': 1, 'tiles': [(led or {}).get('id', 'x'), None]}]
    code, out = call('/api/esp', {'action': 'deck_set', 'id': GW, 'caps': caps, 'pages': pages}, S)
    check(code == 200, 'laid out: %s %r' % (code, out))
    lay = until(lambda: gw.deck_layouts and gw.deck_layouts[-1], 10)
    rev = (lay or {}).get('rev')
    check(bool(rev), 'the layout went: rev %r' % rev)
    n_lay = len(gw.deck_layouts)
    restart()                                           # no card: the layout again, as before
    check(until(lambda: len(gw.deck_layouts) > n_lay, 10), 'restarted without a card: the layout sent again')
    n_lay, n_st = len(gw.deck_layouts), len(gw.deck_states)
    sha = 'ab' * 32
    gw.cache = {'deck': rev}
    gw.deck_held = [[0, 0, sha, 151, 202], [5, 3, 'NOT A SHA', 10, 10]]
    restart()                                           # the card brought it back
    check(until(lambda: len(gw.deck_states) > n_st, 10), 'with the card: every tile\'s state sent: %r' % gw.deck_states[n_st:])
    time.sleep(1.5)
    check(len(gw.deck_layouts) == n_lay, 'with the card: the layout not sent again (%d -> %d)' % (n_lay, len(gw.deck_layouts)))
    # what the card holds seeded deck_imgs (a picture drawn the same is not sent again); with no Node.js here the
    # ticker then clears what the gateway holds (its own drawing back) - which shows ZIGMon knew of the picture
    check(any('came back from its microSD card - rev %d, 1 picture held' % rev in x for x in LOG), 'one picture of the list taken (the bad entry not): %r'
          % [x for x in LOG if 'microSD' in x])
    check(until(lambda: any(c.get('clear') and c.get('page') == 0 and c.get('tile') == 0 for c in gw.deck_image_calls), 10),
          'ZIGMon knew the card\'s picture of tile 0/0 (cleared it: no drawing here)')
    check(any('came back from its microSD card' in x for x in LOG), 'said in the log')
    gw.cache = {'deck': rev + 1}                          # another revision on the card: sent as before
    n_lay = len(gw.deck_layouts)
    restart()
    check(until(lambda: len(gw.deck_layouts) > n_lay, 10), 'a card with another revision: the layout sent again')

    print('a sound on the card')
    row = d.esp_row(GW)
    check(any(r['id'] == GW for r in d.audio_rows()), 'an audio gateway')
    st = d._aud()
    with st['lock']:
        st['status'].pop(GW, None)
    d._aud_status_refresh(row, wait=True)
    check(gw.sd_lists == 1, 'its card\'s files asked once: %d' % gw.sd_lists)
    with st['lock']:
        st['status'][GW]['at'] = 0
    d._aud_status_refresh(row, wait=True)
    check(gw.sd_lists == 1, 'not again while the card\'s rev stays: %d' % gw.sd_lists)
    gw.sd_rev += 1
    gw.sd_files.append({'path': '/sounds/chime.mp3', 'name': 'chime.mp3', 'dir': 'sounds', 'size': 40000, 'ms': 2500,
                        'mtime': 1798650000, 'kind': 'mp3'})
    with st['lock']:
        st['status'][GW]['at'] = 0
    d._aud_status_refresh(row, wait=True)
    check(gw.sd_lists == 2, 'again once its rev moved: %d' % gw.sd_lists)
    view = d.audio_gw_view(row).get('sd') or {}
    check(view.get('mounted') is True and [f['path'] for f in view.get('files') or []] ==
          ['/sounds/doorbell.wav', '/rec/rec-20261230-174502.wav', '/sounds/chime.mp3'] and view.get('record_to') == 'zigmon',
          'the gateway\'s view: the card and its files: %r' % view)
    r = d.audio_play('sd:/sounds/doorbell.wav', [GW], volume=70, priority=2, repeat='n2', origin='test')
    p = gw.audio_plays[-1] if gw.audio_plays else {}
    check(r['results'].get(GW) == 'ok' and p.get('url') == 'sd:/sounds/doorbell.wav' and p.get('loop') == 2 and p.get('volume') == 70
          and p.get('priority') == 2 and p.get('title') == 'doorbell.wav' and p.get('id') == r['id'],
          'played from its card, twice, nothing streamed: %r %r' % (r, p))
    check(not any(t.get('play') == r['id'] for t in st['tokens'].values()), 'no fetch token made for it')
    d.audio_play('sd:/sounds/chime.mp3', '*', repeat='s30', origin='test')
    p = gw.audio_plays[-1]
    check(p.get('url') == 'sd:/sounds/chime.mp3' and p.get('loop') == -1 and p.get('until_ms') == 30000, '"*": the gateway whose card has it, 30 s: %r' % p)
    for sid, why in (('sd:/sounds/nothing.wav', 'a file no card has'), ('sd:/sounds/../zigmon/deck.bin', '..'),
                     ('sd:/zigmon/x.wav', 'another folder'), ('sd:/sounds/x.txt', 'not .wav / .mp3')):
        try:
            d.audio_play(sid, '*', origin='test')
            check(False, 'refused: ' + why)
        except ValueError:
            pass
    n = len(gw.audio_plays)
    rr = d.audio_play('sd:/sounds/missing.wav', [GW], origin='test')
    check(rr['results'].get(GW) != 'ok' and 'not on the card' in rr['results'].get(GW, ''), 'the gateway\'s refusal said: %r' % rr)

    print('a recording onto the card')
    gw.sd_record_to = 'sd'
    out = d.audio_capture(GW, 20, origin='test')
    check(out.get('to') == 'sd' and out.get('file') == '/rec/rec-20261230-190000.wav', 'kept on its card: %r' % out)
    with st['lock']:
        check(not any(c['gw'] == GW and not c['ended'] for c in st['caps'].values()), 'no recording waits here for chunks')
    check(any('onto its microSD card' in x for x in LOG), 'said in the log')
    gw.sd_record_to = 'zigmon'
    out = d.audio_capture(GW, 20, origin='test')
    check('to' not in out, 'to ZIGMon as before: %r' % out)
    d.audio_capture_stop(GW, 'test')
finally:
    try:
        gw.stop()
    except Exception:                                       # noqa: BLE001
        pass
    d.stop() if hasattr(d, 'stop') else None
    api.stop() if hasattr(api, 'stop') else None

print()
if bad:
    print('%d failed' % len(bad))
    sys.exit(1)
print('all good')
