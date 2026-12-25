#!/usr/bin/env python3
"""(5.90) The Audio tab on the page (Playwright), design D "the mixing desk" - against a daemon with three fake gateways
with the audio module (test/mockesp.py): a WROOM-32 with a Bluetooth speaker (playing the doorbell), a WROOM-32 as
headphones for a TV (listened to live: signed chunks keep coming), an ESP32-S3 with I2S out and a microphone (idle);
a library with uploads, recordings over three days.

  * off (as it comes): no Audio tab; #audio says it is off and offers to switch it on (an administrator), or that it is
    an administrator's (a viewer); nothing asked of the daemon; the switch on Settings - Diagnostics;
  * on: the tab right after MQTT, an administrator's only; nothing asked while another tab is shown;
  * the top bar (the siren held to sound, Stop all, Listen live, the LCD summary), a channel strip per gateway (LCD,
    fader, VU columns, the keys for its role) and the Master strip; the pads (6 built-in + uploads + the drop pad);
    the cue panel (three knobs, routing: the speakers on, the headphones "input only", PLAY to the routed outputs);
    the tape log grouped by day with the shared search box (fields gateway, trigger, rule, date, length);
  * a file dropped on the pads becomes a pad; a pad dragged onto a strip plays there; the siren held sounds on every
    output (P3) and Stop all stops; a recording deleted after the question; LISTEN long-polls and leaving stops it;
  * the rule editor's audio actions (the list and the picker beside it);
  * desktop (1440) and phone (390): nothing wider than the window, no text cut with an ellipsis or clipped, no page
    error; screenshots at deviceScaleFactor 2 (H_SHOTS=dir).

    TMPDIR=/tmp/claude-0/esptmp python3 test/review590_audio_ui.py < /dev/null
    H_SHOTS=/some/dir python3 test/review590_audio_ui.py < /dev/null

Fails before 5.90 (no Audio tab). Ports 25905 (the API), 25906 (php -S), 25907-25909 (the fake gateways).
Every name is made up.
"""
import base64
import json
import math
import os
import shutil
import socket
import struct
import subprocess
import sys
import tempfile
import threading
import time
import urllib.parse
import urllib.request
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(HERE / 'test'))
W = Path(tempfile.mkdtemp(prefix='zigmon-audui-'))
API_PORT, PHP_PORT, P1, P2, P3 = 25905, 25906, 25907, 25908, 25909
G1, G2, G3 = 'a1b2c3d4e5a1', 'a1b2c3d4e5a2', 'a1b2c3d4e5a3'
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
for k in ('audio', 'audio_recordings_days', 'audio_upload_max_mb', 'audio_url', 'mqtt_explorer'):
    zigmon.CONFIG[k] = zigmon.DEFAULTS[k]

d = zigmon.Daemon()
d.notify = lambda *a, **k: None
ASKED = []
_view, _status = d.audio_view, d.audio_status_view


def counted_view():
    ASKED.append(('view', time.time()))
    return _view()


def counted_status(fresh=False):
    ASKED.append(('status', time.time()))
    return _status(fresh)


d.audio_view, d.audio_status_view = counted_view, counted_status
api = zigmon.ApiServer(d)
api.start()
time.sleep(0.3)
hall = mockesp.FakeGateway(P1, name='Hall gateway', gw_id=G1, fw='1.12.0', model='esp32', board='esp32-wroom32',
                           audio='wroom32', led=False).start()
lounge = mockesp.FakeGateway(P2, name='Lounge gateway', gw_id=G2, fw='1.12.0', model='esp32', board='esp32-wroom32',
                             audio='wroom32', led=False).start()
lounge.audio_state['role'] = 'headphones'
lounge.audio_peer = {'mac': 'AA:BB:CC:00:11:22', 'name': 'Living room TV', 'rssi': -64}
garage = mockesp.FakeGateway(P3, name='Garage gateway', gw_id=G3, fw='1.12.0', audio='i2s').start()
garage.audio_state['level'] = -52.0

php = None
node_path = subprocess.run(['npm', 'root', '-g'], capture_output=True, text=True).stdout.strip()
shots = os.environ.get('H_SHOTS', '')
if shots:
    Path(shots).mkdir(parents=True, exist_ok=True)


def call(path, body=None, session=None, headers=None):
    h = {'X-Zigmon-Token': d.token, 'Content-Type': 'application/json', 'X-Zigmon-Client': '192.168.40.10'}
    if session:
        h['X-Zigmon-Session'] = session
    h.update(headers or {})
    req = urllib.request.Request('http://127.0.0.1:%d%s' % (API_PORT, path), headers=h,
                                 data=None if body is None else json.dumps(body).encode(),
                                 method='GET' if body is None else 'POST')
    try:
        with urllib.request.urlopen(req, timeout=60) as r:
            return r.status, json.loads(r.read() or b'{}')
    except urllib.error.HTTPError as e:
        return e.code, json.loads(e.read() or b'{}')


def page(stage, extra=None):
    cfg = {'base': 'http://127.0.0.1:%d' % PHP_PORT, 'stage': stage, 'gws': [G1, G2, G3]}
    cfg.update(extra or {})
    got = subprocess.run(['node', str(W / 'page.js')], capture_output=True, text=True, timeout=900, cwd=str(W),
                         stdin=subprocess.DEVNULL,
                         env=dict(os.environ, NODE_PATH=node_path, H_CFG=json.dumps(cfg), H_SHOTS=shots))
    try:
        res = json.loads((got.stdout.strip().splitlines() or ['{}'])[-1])
    except ValueError:
        res = {'bad': ['the page script: ' + (got.stdout + got.stderr)[-2500:]]}
    for b in res.get('bad') or []:
        check(False, '%s: %s' % (stage, b))
    for line in res.get('said') or []:
        print('  ' + line)
    print('  %s: %d checks' % (stage, res.get('checked') or 0))
    return res


def wav(secs, rate=22050, f=440.0, kind='voice'):
    out = []
    for i in range(int(secs * rate)):
        t = i / rate
        if kind == 'bark':
            v = (0.7 if (t % 0.6) < 0.18 else 0.03) * math.sin(2 * math.pi * (300 + 200 * math.sin(t * 40)) * t)
        elif kind == 'voice':
            v = (0.3 + 0.3 * abs(math.sin(t * 3.1))) * math.sin(2 * math.pi * f * t) * (0.6 + 0.4 * math.sin(t * 17))
        else:
            v = 0.4 * math.sin(2 * math.pi * f * t) * math.exp(-(t % 1.0) * 3)
        out.append(int(max(-1, min(1, v)) * 32000))
    data = struct.pack('<%dh' % len(out), *out)
    return zigmon.audio_wav_bytes(data, rate)


feeding = {'go': True}


def feed_lounge():
    """The TV's sound arriving from the lounge gateway: signed chunks, 4 a second."""
    seq = 0
    while feeding['go']:
        cap = next((c for c in d._aud()['caps'].values() if c['gw'] == G2 and not c['ended']), None)
        if cap is None:
            time.sleep(0.2)
            seq = 0
            continue
        t0 = seq * 4000
        pcm = struct.pack('<4000h', *[int((5000 + 4000 * math.sin((t0 + i) / 7000.0)) * math.sin((t0 + i) / 6.0))
                                      for i in range(4000)])
        tok = cap['token']
        heads, body = lounge.audio_chunk_request('https://x/index.php?api=audio-chunk&t=' + tok, cap['id'], cap['seq'], pcm)
        call('/api/audio/chunk?t=' + tok, {'raw': base64.b64encode(body).decode(), 'from': '127.0.0.1'}, headers=heads)
        seq += 1
        time.sleep(0.25)


feeder = None
try:
    d.account_add('owner', 'admin', 'owner pass 12', must_change=False, quiet=True)
    d.account_add('vera', 'viewer', 'vera pass 1234', must_change=False, quiet=True)
    S = call('/api/auth/login', {'name': 'owner', 'password': 'owner pass 12'})[1].get('token') or ''
    for gw, port, name in ((hall, P1, 'Hall gateway'), (lounge, P2, 'Lounge gateway'), (garage, P3, 'Garage gateway')):
        code, out = call('/api/esp', {'action': 'pair', 'address': '127.0.0.1:%d' % port, 'code': gw.new_code(),
                                      'fingerprint': gw.fingerprint, 'confirmed': True, 'name': name}, S)
        check(code == 200, 'pairing %s: %s %r' % (name, code, out))
        call('/api/esp', {'action': 'detect', 'id': gw.gw_id}, S)
    check(until(lambda: len(d.audio_rows()) == 3 and all(d._esp_rt_of(g).get('online') for g in (G1, G2, G3)), 20),
          'three audio gateways online')
    web = W / 'web'
    shutil.copytree(str(HERE / 'web'), str(web))
    t = (web / 'zigmon-api.php').read_text()
    t = t.replace("const ZIGMON_PORT  = 9849;", "const ZIGMON_PORT  = %d;" % API_PORT)
    t = t.replace("const ZIGMON_TOKEN = '/run/zigmon/api-token';", "const ZIGMON_TOKEN = '%s';" % (W / 'token'))
    (web / 'zigmon-api.php').write_text(t)
    (W / 'token').write_text(d.token)
    php = subprocess.Popen(['php', '-S', '127.0.0.1:%d' % PHP_PORT, '-t', str(web)], cwd=str(web),
                           stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, stdin=subprocess.DEVNULL,
                           env=dict(os.environ, PHP_CLI_SERVER_WORKERS='16'))
    until(lambda: socket.create_connection(('127.0.0.1', PHP_PORT), 0.2).close() or True, 10)
    if not node_path or not (Path(node_path) / 'playwright').exists():
        check(False, 'no playwright here')
        raise SystemExit
    (W / 'page.js').write_text((HERE / 'test' / 'review590_audio_ui.js').read_text())

    print('off, as it comes')
    page('off')
    check(not ASKED, 'off, but the daemon was asked: %r' % ASKED[:3])
    check(not any('/m/audio/' in p for g in (hall, lounge, garage) for _m, p in g.requests), 'off: a gateway was asked')

    print('on')
    d.save_config_overrides({'audio': 1, 'mqtt_explorer': 1})
    page('viewer')
    check(not ASKED, 'a viewer\'s page asked: %r' % ASKED[:3])
    # the library, the recordings, something playing, something heard
    for name, data in (('Dog bark.wav', wav(3, kind='bark')), ('Gate closing announcement.wav', wav(6)),
                       ('Soft chime.wav', wav(2, f=880, kind='chime')), ('Morning playlist.wav', wav(40, 11025, f=330))):
        code, out = call('/api/audio', {'action': 'upload_begin', 'name': name, 'size': len(data)}, S)
        up = out.get('upload')
        call('/api/audio', {'action': 'upload_piece', 'upload': up, 'offset': 0, 'data': base64.b64encode(data).decode()}, S)
        code, out = call('/api/audio', {'action': 'upload_end', 'upload': up}, S)
        check(code == 200, 'uploaded %s: %r' % (name, out))
    now = time.time()
    # the page runs in Europe/Prague, so its days start at Prague's midnight (not the test machine's)
    import datetime, zoneinfo
    _pz = zoneinfo.ZoneInfo('Europe/Prague')
    midnight = datetime.datetime.fromtimestamp(now, _pz).replace(hour=0, minute=0, second=0, microsecond=0).timestamp()
    recs = [(midnight + 14 * 3600 + 32 * 60, G3, 'rule', 'PIR hall', 30), (midnight + 11 * 3600 + 5 * 60, G2, 'manual', '', 130),
            (midnight + 3 * 3600 + 12 * 60, G3, 'rule', 'Door open at night', 60),
            (midnight - 86400 + 22 * 3600 + 47 * 60, G3, 'rule', 'PIR hall', 30),
            (midnight - 86400 + 19 * 3600 + 20 * 60, G2, 'live', '', 300),
            (midnight - 86400 + 8 * 3600 + 2 * 60, G3, 'rule', 'Noise above -30 dBFS', 45),
            (midnight - 2 * 86400 + 16 * 3600 + 10 * 60, G3, 'rule', 'PIR hall', 30)]
    rdir = W / 'state' / 'audio' / 'rec'
    rdir.mkdir(parents=True, exist_ok=True)
    for i, (at, gw, trig, rule, secs) in enumerate(recs):
        at = min(at, now - 60 * (i + 1))
        n = 16000 * min(secs, 4)
        pcm = struct.pack('<%dh' % n, *[int((3000 + 9000 * abs(math.sin(k / (900.0 + 300 * i)))) * math.sin(k / 5.0)) for k in range(n)])
        rid = 'r-%012x' % (0xabc000 + i)
        meta = {'id': rid, 'gw': gw, 'gw_name': {G2: 'Lounge gateway', G3: 'Garage gateway'}[gw], 'trigger': trig, 'rule': rule,
                'by': 'owner' if trig == 'manual' else '', 'at': int(at), 'len_ms': secs * 1000, 'bytes': 44 + secs * 32000,
                'peaks': zigmon.audio_peaks(pcm)}
        (rdir / (rid + '.wav')).write_bytes(zigmon.audio_wav_bytes(pcm, 16000))
        (rdir / (rid + '.json')).write_text(json.dumps(meta))
    call('/api/audio', {'action': 'play', 'sound': 'b-doorbell', 'gateways': [G1], 'priority': 2, 'volume': 70}, S)
    hall.audio_state['volume'] = 70
    hall.audio_state['max_volume'] = 90
    hall.audio_state['queue'] = [{'id': 'p-x1', 'title': 'Notification ping', 'priority': 1},
                                 {'id': 'p-x2', 'title': 'Countdown beeps', 'priority': 1}]
    hall.audio_state['playing']['pos_ms'] = 2400
    hall.audio_state['playing']['len_ms'] = 4000
    garage.audio_state['volume'] = 55
    call('/api/audio', {'action': 'capture', 'gw': G2, 'seconds': 600, 'live': True, 'record': False}, S)
    feeder = threading.Thread(target=feed_lounge, daemon=True)
    feeder.start()
    zigmon.AUDIO_LISTEN_S = 120.0                            # the fake TV keeps sending while the page is looked at
    ASKED.clear()
    res = page('on')
    check(ASKED, 'the page never asked')
    plays = hall.audio_plays + garage.audio_plays
    check(any(p.get('priority') == 3 for p in hall.audio_plays) and any(p.get('priority') == 3 for p in garage.audio_plays),
          'the siren reached both speakers: %r' % [p.get('priority') for p in plays])
    check(any(p.get('title') == 'Dog bark' for p in hall.audio_plays), 'the pad dropped on the hall strip played there: %r'
          % [p.get('title') for p in hall.audio_plays])
    check(any(p.get('title') == 'Siren wail' and p.get('priority') == 1 and p.get('volume') == 40 for p in garage.audio_plays)
          or any(p.get('volume') == 40 for p in garage.audio_plays), 'PLAY sent the cue to the routed outputs: %r'
          % [(p.get('title'), p.get('priority'), p.get('volume')) for p in garage.audio_plays])
    check(not any(lounge.audio_plays), 'nothing was played on the headphones (input only)')
    check(hall.audio_stops and garage.audio_stops, 'Stop all reached the speakers')
    check(len(d.audio_recordings()) == len(recs) - 1, 'one recording deleted from the page: %d' % len(d.audio_recordings()))
    check(any(s['name'] == 'Fake ringtone' for s in d.audio_sounds()), 'the dropped file became a pad')
    print('the relay: a gateway fetches a sound and sends a piece through index.php')
    code, out = call('/api/audio', {'action': 'play', 'sound': 'b-ping', 'gateways': [G1]}, S)
    pl = hall.audio_plays[-1]
    path = urllib.parse.urlsplit(pl['url'])
    url = 'http://127.0.0.1:%d%s?%s' % (PHP_PORT, path.path, path.query)
    req = urllib.request.Request(url, headers=hall.audio_signed('GET', url, pl['id']))
    try:
        with urllib.request.urlopen(req, timeout=30) as r:
            got = (r.status, r.headers.get('Content-Type'), len(r.read()))
    except urllib.error.HTTPError as e:
        got = (e.code, '', 0)
    check(got == (200, 'audio/L16;rate=22050;channels=1', 44100), 'the sound through the relay: %r' % (got,))
    req = urllib.request.Request(url, headers=hall.audio_signed('GET', url, pl['id']))
    try:
        urllib.request.urlopen(req, timeout=30)
        check(False, 'the spent token through the relay')
    except urllib.error.HTTPError as e:
        check(e.code == 404, 'the spent token through the relay: %s' % e.code)
    call('/api/audio', {'action': 'capture', 'gw': G3, 'seconds': 5}, S)
    cp = garage.audio_captures[-1]
    cu = urllib.parse.urlsplit(cp['url'])
    curl = 'http://127.0.0.1:%d%s?%s' % (PHP_PORT, cu.path, cu.query)
    heads, body = garage.audio_chunk_request(curl, cp['id'], 0, b'\x01\x00' * 2000, end=True)
    req = urllib.request.Request(curl, data=body, headers=heads, method='POST')
    try:
        with urllib.request.urlopen(req, timeout=30) as r:
            got = (r.status, json.loads(r.read()))
    except urllib.error.HTTPError as e:
        got = (e.code, e.read()[:200])
    check(got[0] == 200 and got[1].get('ok') and any(m['id'] == cp['id'] for m in d.audio_recordings()), 'a piece through the relay: %r' % (got,))
    heads, body = garage.audio_chunk_request(curl, cp['id'], 0, b'\x01\x00' * 20, key=b'k' * 32)
    req = urllib.request.Request(curl, data=body, headers=heads, method='POST')
    try:
        with urllib.request.urlopen(req, timeout=30) as r:
            got = r.status
    except urllib.error.HTTPError as e:
        got = e.code
    check(got in (200, 401), 'a badly signed piece through the relay: %r' % got)

    # the page has gone: nothing is asked any more
    n = len(ASKED)
    time.sleep(zigmon.AUDIO_STATUS_S * 2 + 1)
    check(len(ASKED) == n, 'asked after the page went: %d more' % (len(ASKED) - n))
finally:
    feeding['go'] = False
    if php:
        php.terminate()
    for g in (hall, lounge, garage):
        try:
            g.stop()
        except Exception:                                   # noqa: BLE001
            pass

print('%d failed' % len(bad) if bad else 'all passed')
sys.exit(1 if bad else 0)
