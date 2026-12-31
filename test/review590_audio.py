#!/usr/bin/env python3
"""(5.90) Audio on the gateways - the daemon's side (esp32/PROTOCOL.md 24), against two fake gateways with the audio
module (test/mockesp.py: a gateway with Bluetooth Classic, an ESP32-S3 with I2S).

  * off as it comes (audio 0): every road says only that it is off; a viewer and somebody not signed in are refused
    whatever the switch says; the editors are offered no audio target;
  * the built-in sounds made here: six of them, s16le mono 22 050 Hz, each its length; served as WAV;
  * uploads (in BASE64 pieces): WAVs of other rates, channels and widths (8, 16, 24 bits, 32-bit float, extensible)
    converted to 22 050 Hz mono; mp3 without ffmpeg refused with the reason; not audio, too big refused; names
    cleaned; rename, delete, a built-in kept;
  * play on two gateways at once: each told its own one-use URL, the priority, the title, the length; the URL
    served once (audio/L16;rate=22050;channels=1, its length), not twice, not after it ran out; a repeat served as
    one longer stream; a higher priority preempts; stop reaches both and spends what was not fetched; the volume;
  * capture: the gateway told where to send; chunks signed with its key in order are kept as a WAV (16 kHz mono)
    with its waveform; a bad signature (a security event), another gateway, the wrong order, a spent capture refused;
    live listening: the newest pieces, long-polled; nobody listening - the capture stopped on the gateway;
  * recordings: listed, served, deleted; older than the days set deleted by the sweep;
  * the rule actions: audio:* / audio:<gw> with sound:..., record:N, stop-sound validated (a wrong one refused) and
    run (the siren as priority 3 until stopped), each logged with who did it.

    TMPDIR=/tmp/claude-0/esptmp python3 test/review590_audio.py < /dev/null

Fails before 5.90 (no /api/audio). Ports 25900 (the API), 25901 / 25902 (the fake gateways). Every name is made up.
"""
import base64
import json
import math
import socket
import re
import struct
import sys
import tempfile
import time
import urllib.error
import urllib.parse
import urllib.request
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(HERE / 'test'))
W = Path(tempfile.mkdtemp(prefix='zigmon-audio-'))
API_PORT, GW1_PORT, GW2_PORT = 25900, 25901, 25902
GW1, GW2 = 'a1b2c3d4e5f1', 'a1b2c3d4e5f2'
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
for k in ('audio', 'audio_recordings_days', 'audio_upload_max_mb', 'audio_url'):
    zigmon.CONFIG[k] = zigmon.DEFAULTS[k]                   # whatever this machine's file says: the defaults

d = zigmon.Daemon()
d.notify = lambda *a, **k: None
api = zigmon.ApiServer(d)
api.start()
time.sleep(0.3)
hall = mockesp.FakeGateway(GW1_PORT, name='Hall gateway', gw_id=GW1, fw='1.12.0', model='esp32', board='generic',
                           audio='bt', led=False).start()
garage = mockesp.FakeGateway(GW2_PORT, name='Garage gateway', gw_id=GW2, fw='1.12.0', audio='i2s').start()


def call(path, body=None, session=None, raw=False, headers=None):
    h = {'X-Zigmon-Token': d.token, 'Content-Type': 'application/json', 'X-Zigmon-Client': '192.168.40.10'}
    if session:
        h['X-Zigmon-Session'] = session
    h.update(headers or {})
    req = urllib.request.Request('http://127.0.0.1:%d%s' % (API_PORT, path), headers=h,
                                 data=None if body is None else json.dumps(body).encode(),
                                 method='GET' if body is None else 'POST')
    try:
        with urllib.request.urlopen(req, timeout=60) as r:
            data = r.read()
            return (r.status, data, dict(r.headers)) if raw else (r.status, json.loads(data or b'{}'))
    except urllib.error.HTTPError as e:
        data = e.read()
        if raw:
            return e.code, data, dict(e.headers)
        try:
            return e.code, json.loads(data or b'{}')
        except ValueError:
            return e.code, {}


def audio(body):
    return call('/api/audio', body, S)


def wav(samples, rate, ch=1, width=2, fmt=1, extensible=False):
    """A WAV of float samples (-1..1), interleaved when ch > 1."""
    if fmt == 3:
        data = struct.pack('<%df' % len(samples), *samples)
        width = 4
    elif width == 1:
        data = bytes(int(128 + x * 127) for x in samples)
    elif width == 2:
        data = struct.pack('<%dh' % len(samples), *[int(x * 32767) for x in samples])
    elif width == 3:
        data = b''.join(int(x * 8388607).to_bytes(3, 'little', signed=True) for x in samples)
    else:
        data = struct.pack('<%di' % len(samples), *[int(x * 2147483647) for x in samples])
    tag = 0xFFFE if extensible else fmt
    fmtc = struct.pack('<HHIIHH', tag, ch, rate, rate * ch * width, ch * width, width * 8)
    if extensible:
        fmtc += struct.pack('<HHI', 22, width * 8, 0) + struct.pack('<H', fmt) + b'\x00\x00\x00\x00\x10\x00\x80\x00\x00\xaa\x00\x38\x9b\x71'
    body = b'WAVE' + b'fmt ' + struct.pack('<I', len(fmtc)) + fmtc + b'LIST' + struct.pack('<I', 4) + b'INFO' \
        + b'data' + struct.pack('<I', len(data)) + data
    return b'RIFF' + struct.pack('<I', len(body)) + body


def tone(secs, rate, ch=1, f=440.0):
    out = []
    for i in range(int(secs * rate)):
        v = 0.5 * math.sin(2 * math.pi * f * i / rate)
        out.extend([v] * ch)
    return out


def upload(name, data, piece=None):
    code, out = audio({'action': 'upload_begin', 'name': name, 'size': len(data)})
    if code != 200:
        return code, out
    piece = piece or out['piece']
    for off in range(0, len(data), piece):
        code, got = audio({'action': 'upload_piece', 'upload': out['upload'], 'offset': off,
                           'data': base64.b64encode(data[off:off + piece]).decode()})
        if code != 200:
            return code, got
    return audio({'action': 'upload_end', 'upload': out['upload']})


def sounds():
    return {s['id']: s for s in call('/api/audio', session=S)[1].get('sounds') or []}


def chunk(gw, cap, seq, pcm, end=False, **kw):
    heads, body = gw.audio_chunk_request(cap['url'], cap['id'], seq, pcm, end=end, **kw)
    tok = urllib.parse.parse_qs(urllib.parse.urlsplit(cap['url']).query)['t'][0]
    return call('/api/audio/chunk?t=' + tok, {'raw': base64.b64encode(body).decode(), 'from': '192.168.40.41'},
                headers=heads)


def fetch(gw, play, rng=None, **kw):
    """A gateway's GET of the sound it was told to play, signed (24.5)."""
    tok = urllib.parse.parse_qs(urllib.parse.urlsplit(play['url']).query)['t'][0]
    heads = gw.audio_signed('GET', play['url'], play['id'], **kw)
    if rng is not None:
        heads['Range'] = 'bytes=%d-' % rng
    return call('/api/audio/fetch?t=' + tok, raw=True, headers=heads)


def events(kind='audio'):
    return [e['text'] for e in d.store.events(500) if e.get('kind') == kind] if hasattr(d.store, 'events') else []


S = ''
try:
    d.account_add('owner', 'admin', 'owner pass 12', must_change=False, quiet=True)
    d.account_add('vera', 'viewer', 'vera pass 1234', must_change=False, quiet=True)
    S = call('/api/auth/login', {'name': 'owner', 'password': 'owner pass 12'})[1].get('token') or ''
    V = call('/api/auth/login', {'name': 'vera', 'password': 'vera pass 1234'})[1].get('token') or ''
    check(S and V, 'signed in')
    for gw, port, name in ((hall, GW1_PORT, 'Hall gateway'), (garage, GW2_PORT, 'Garage gateway')):
        code, out = call('/api/esp', {'action': 'pair', 'address': '127.0.0.1:%d' % port, 'code': gw.new_code(),
                                      'fingerprint': gw.fingerprint, 'confirmed': True, 'name': name}, S)
        check(code == 200, 'pairing %s: %s %r' % (name, code, out))
        code, out = call('/api/esp', {'action': 'detect', 'id': gw.gw_id}, S)
        check(code == 200, 'detect %s: %s %r' % (name, code, out))
    check(until(lambda: len(d.audio_rows()) == 2, 15), 'both gateways described with the audio module: %r'
          % [r.get('described') for r in d.esp_rows()])

    print('the signature of a gateway\'s call (esp32 PROTOCOL.md 24.5, its vectors)')
    vk = bytes(range(32))
    check(zigmon.audio_gw_sig(vk, 'gw-test-01', '1767225600', '00112233445566778899aabbccddeeff', 'POST', '/index.php?api=esp-audio-up&t=abc',
                              'rec-1', '3', True, bytes([1, 0, 2, 0])) == 'c44558cdfe7d1a8788985c4073d375b3ea89878e7b8b510325916e37e1f4aea6'
          and zigmon.audio_gw_sig(vk, 'gw-test-01', '1767225600', '00112233445566778899aabbccddeeff', 'GET', '/index.php?api=esp-audio&t=xyz',
                                  'snd-7', '', False, b'') == '69e0d373c1ba6ecace6f793d801dd3c60a3a438df30d221a2063adf3237e0133',
          'the vectors of PROTOCOL.md 24.5')

    print('off, as it comes')
    check(zigmon.DEFAULTS['audio'] == 0 and not d.audio_enabled(), 'audio is off by default')
    for path in ('/api/audio', '/api/audio/status', '/api/audio/sound?id=b-ping', '/api/audio/live?gw=' + GW1):
        code, out = call(path, session=S)
        check(code == 404 and out.get('off') is True, 'off: %s %s %r' % (path, code, out))
    code, out = audio({'action': 'play', 'sound': 'b-ping', 'gateways': '*'})
    check(code == 404 and out.get('off') and not hall.audio_plays, 'off: a play refused, nothing sent: %s %r' % (code, out))
    check(not any(t['value'].startswith('audio:') for t in json.loads(d.status_body()).get('switch_targets') or []),
          'off: no audio target offered')
    code, out = call('/api/audio', session=V)
    check(code == 403, 'a viewer refused: %s %r' % (code, out))
    code, out = call('/api/audio')
    check(code == 403, 'nobody signed in refused: %s' % code)
    check(not hall.requests or not any('/m/audio/' in p for _m, p in hall.requests), 'off: nothing asked of a gateway')

    print('on')
    d.save_config_overrides({'audio': 1})
    check(d.audio_enabled(), 'switched on')
    code, out = call('/api/audio', session=V)
    check(code == 403, 'on: a viewer still refused: %s' % code)
    code, out = call('/api/audio', {'action': 'play', 'sound': 'b-ping', 'gateways': '*'}, V)
    check(code == 403, 'on: a viewer may not play: %s %r' % (code, out))

    print('the built-in sounds')
    sd = sounds()
    want = {'b-siren-wail': 8000, 'b-siren-yelp': 6000, 'b-alarm': 5000, 'b-doorbell': 4000, 'b-ping': 1000,
            'b-countdown': 10000}
    for sid, ms in want.items():
        s = sd.get(sid) or {}
        check(s.get('builtin') and s.get('len_ms') == ms and s.get('bytes') == ms * 22050 * 2 // 1000
              and len(s.get('peaks') or []) == zigmon.AUDIO_PEAKS and max(s['peaks']) > 20,
              'built-in %s: %r' % (sid, {k: v for k, v in s.items() if k != 'peaks'}))
    check((W / 'state' / 'audio' / 'sounds' / 'b-siren-wail.pcm').stat().st_size == 8 * 22050 * 2, 'kept on disk once made')
    # (5.93.3) the desktop app's alarm sounds in the library too, each as long as the app's round of it
    # (windows/ZigmonNotifier.Core/Audio.cs AlarmSounds.Render) - and every one the app has, so none is forgotten
    cs = (HERE / 'windows' / 'ZigmonNotifier.Core' / 'Audio.cs').read_text(encoding='utf-8')
    desk = re.findall(r'new AlarmSound\("([a-z]+)", "([^"]+)"', cs)
    check(len(desk) >= 8, 'the desktop app\'s sounds read: %r' % desk)
    secs = {'chime': 1.05, 'doorbell': 1.9, 'bell': 1.6, 'beeps': 1.2, 'pulse': 1.4, 'alarm': 1.0, 'siren': 2.0, 'klaxon': 1.3}
    names = [s.get('name') for s in sd.values()]
    for did, dname in desk:
        s = sd.get('b-desk-' + did) or {}
        n = int(22050 * secs.get(did, 0))
        check(s.get('builtin') and s.get('bytes') == n * 2 and max(s.get('peaks') or [0]) > 20
              and dname.split()[0] in (s.get('name') or ''),
              'the desktop sound %s in the library: %r' % (did, {k: v for k, v in s.items() if k != 'peaks'}))
    check(len(names) == len(set(names)), 'every sound\'s name its own: %r' % names)
    code, out = call('/api/audio', {'action': 'play', 'sound': 'b-desk-klaxon', 'gateways': '*'}, S)
    check(code in (200, 409) and 'no such sound' not in json.dumps(out), 'a desktop sound plays like any built-in: %s %r' % (code, out))
    code, data, heads = call('/api/audio/sound?id=b-ping', session=S, raw=True)
    fmt = struct.unpack('<4sI4s4sIHHIIHH4sI', data[:44]) if len(data) >= 44 else None
    check(code == 200 and heads.get('Content-Type') == 'audio/wav' and fmt and fmt[0] == b'RIFF' and fmt[6] == 1
          and fmt[7] == 22050 and fmt[10] == 16 and fmt[12] == 22050 * 2 and len(data) == 44 + 22050 * 2,
          'b-ping as WAV: %s %r %r' % (code, heads.get('Content-Type'), fmt))

    print('uploads: WAVs converted to 22 050 Hz mono')
    cases = [('Stereo 44k1.wav', wav(tone(1.0, 44100, 2), 44100, 2), 1000),
             ('Phone 8k 8-bit.wav', wav(tone(2.0, 8000), 8000, 1, 1), 2000),
             ('Studio 48k 24-bit.wav', wav(tone(0.5, 48000), 48000, 1, 3), 500),
             ('Float stereo 22k.wav', wav(tone(1.5, 22050, 2), 22050, 2, fmt=3), 1500),
             ('Ext 16k 32-bit.WAV', wav(tone(1.0, 16000), 16000, 1, 4, extensible=True), 1000)]
    made = {}
    for name, data, ms in cases:
        code, out = upload(name, data, piece=4096)
        sid = out.get('sound')
        s = sounds().get(sid) or {}
        made[name] = sid
        pcm = d.audio_sound(sid)[1] if sid else b''
        lvl = zigmon.audio_dbfs(pcm) if pcm else -90
        check(code == 200 and abs(s.get('len_ms', 0) - ms) <= 2 and abs(len(pcm) - ms * 44.1) <= 6 and -12 < lvl < -6
              and s.get('src') == 'wav' and s.get('name') == name.rsplit('.', 1)[0],
              'upload %s: %s %r len %d level %s' % (name, code, out, len(pcm), lvl))
    real_ff = zigmon.audio_ffmpeg
    zigmon.audio_ffmpeg = lambda: None
    code, out = upload('song.mp3', b'ID3\x03\x00\x00\x00\x00\x00\x00' + b'\x00' * 400)
    check(code == 400 and 'ffmpeg' in out.get('error', ''), 'mp3 without ffmpeg: %s %r' % (code, out))
    check(call('/api/audio', session=S)[1].get('formats') == ['wav'] and call('/api/audio', session=S)[1].get('ffmpeg') is False,
          'the tab is told only WAV is taken')
    zigmon.audio_ffmpeg = real_ff
    code, out = upload('notes.txt', b'hello, this is not audio at all' * 10)
    check(code == 400 and 'not a WAV' in out.get('error', ''), 'not audio: %s %r' % (code, out))
    code, out = audio({'action': 'upload_begin', 'name': 'huge.wav', 'size': 21 * 1024 * 1024})
    check(code == 400 and '20 MB' in out.get('error', ''), 'too big: %s %r' % (code, out))
    code, out = upload('\u202e\x07evil\nname  __ with   spaces.flac.wav', wav(tone(0.2, 22050), 22050))
    nm = (sounds().get(out.get('sound')) or {}).get('name') or ''
    check(code == 200 and nm == 'evil name with spaces.flac', 'the name cleaned: %r' % nm)
    code, out = audio({'action': 'rename', 'id': made['Stereo 44k1.wav'], 'name': 'Dog bark'})
    check(code == 200 and sounds()[made['Stereo 44k1.wav']]['name'] == 'Dog bark', 'renamed: %s %r' % (code, out))
    code, out = audio({'action': 'delete', 'id': 'b-ping'})
    check(code == 400 and 'b-ping' in sounds(), 'a built-in is not deleted: %s %r' % (code, out))
    code, out = audio({'action': 'delete', 'id': made['Ext 16k 32-bit.WAV']})
    check(code == 200 and made['Ext 16k 32-bit.WAV'] not in sounds(), 'deleted: %s %r' % (code, out))

    print('the status of each gateway (asked only now)')
    asked_before = len([p for _m, p in hall.requests if p.endswith('/m/audio/status')])
    time.sleep(zigmon.AUDIO_STATUS_S + 1.0)
    check(asked_before == len([p for _m, p in hall.requests if p.endswith('/m/audio/status')]),
          'the status was asked with nobody looking')
    code, out = call('/api/audio/status?fresh=1', session=S)
    gws = {g['id']: g for g in out.get('gateways') or []}
    h, g = gws.get(GW1) or {}, gws.get(GW2) or {}
    check(code == 200 and h.get('caps', {}).get('a2dp_source') and h.get('out') and h.get('in') and h.get('role') == 'speaker'
          and h.get('peer', {}).get('name') == 'Fake BT speaker' and h.get('board_name') == 'ESP32 board (generic)'
          and g.get('caps', {}).get('i2s_out') and g.get('volume') == 60, 'the status: %s %r' % (code, out))

    print('play on two gateways at once')
    code, out = audio({'action': 'play', 'sound': 'b-ping', 'gateways': [GW1, GW2], 'priority': 2, 'volume': 70})
    check(code == 200 and out.get('results') == {GW1: 'ok', GW2: 'ok'}, 'played: %s %r' % (code, out))
    p1, p2 = (hall.audio_plays or [{}])[-1], (garage.audio_plays or [{}])[-1]
    check(p1.get('priority') == 2 and p2.get('priority') == 2 and p1.get('volume') == 70 and p1.get('title') == 'Notification ping'
          and p1.get('len_ms') == 1000 and p1.get('id') == p2.get('id') == out.get('id'), 'what each was told: %r %r' % (p1, p2))
    u1, u2 = p1.get('url', ''), p2.get('url', '')
    check(u1 != u2 and '/index.php?api=audio-fetch&t=' in u2 and u2.startswith('https://127.0.0.1/'), 'each its own URL: %r %r' % (u1, u2))
    # (5.91) no plain-HTTP road any more (the ESP32-WROOM-32 went): every gateway over https
    check(u1.startswith('https://127.0.0.1/index.php?api=audio-fetch&t='), 'the Bluetooth gateway over https too: %r' % u1)
    t1 = urllib.parse.parse_qs(urllib.parse.urlsplit(u1).query)['t'][0]
    code, data, heads = call('/api/audio/fetch?t=' + t1, raw=True)
    check(code == 404, 'an unsigned fetch refused: %s' % code)
    code, data, heads = fetch(garage, p1)
    check(code == 404, 'another gateway\'s signature refused: %s' % code)
    code, data, heads = fetch(hall, p1)
    check(code == 200 and heads.get('Content-Type') == 'audio/L16;rate=22050;channels=1' and len(data) == 44100
          and heads.get('Content-Length') == '44100' and data == d.audio_sound('b-ping')[1],
          'fetched once: %s %r %d' % (code, heads.get('Content-Type'), len(data)))
    code, data, heads = fetch(hall, p1)
    check(code == 404, 'the same token a second time: %s' % code)
    code, data, heads = fetch(hall, p1, rng=40000)
    check(code == 206 and len(data) == 4100 and heads.get('Content-Range') == 'bytes 40000-44099/44100'
          and data == d.audio_sound('b-ping')[1][40000:], 'a resume (Range) while it plays: %s %r %d' % (code, heads.get('Content-Range'), len(data)))
    t2 = urllib.parse.parse_qs(urllib.parse.urlsplit(u2).query)['t'][0]
    with d._aud()['lock']:
        d._aud()['tokens'][t2]['exp'] = time.time() - 1
    code, data, heads = fetch(garage, p2)
    check(code == 404, 'a token that ran out: %s' % code)
    code, out = audio({'action': 'play', 'sound': 'b-ping', 'gateways': [GW2], 'repeat': 'n3'})
    code, data, _h = fetch(garage, garage.audio_plays[-1])
    check(code == 200 and len(data) == 3 * 44100 and garage.audio_plays[-1].get('len_ms') == 3000, '3 times: %d' % len(data))
    code, out = audio({'action': 'play', 'sound': made['Phone 8k 8-bit.wav'], 'gateways': [GW2], 'repeat': 's5'})
    code, data, _h = fetch(garage, garage.audio_plays[-1])
    check(code == 200 and len(data) == 5 * 44100, 'for 5 s (a 2 s sound): %d' % len(data))
    code, out = audio({'action': 'play', 'sound': 'b-doorbell', 'gateways': [GW1], 'priority': 1})
    code, out = audio({'action': 'siren', 'on': True, 'gateways': [GW1]})
    check(code == 200 and hall.audio_plays[-1].get('priority') == 3 and 'len_ms' not in hall.audio_plays[-1]
          and hall.audio_state['playing']['priority'] == 3, 'the siren preempts: %r' % hall.audio_state)
    st = call('/api/audio/status?fresh=1', session=S)[1]
    check(st.get('siren') is True and any(p['priority'] == 3 for p in st.get('plays') or []), 'the siren is said to sound')
    p5 = dict(hall.audio_plays[-1])
    code, out = audio({'action': 'stop'})
    check(code == 200 and hall.audio_stops and garage.audio_stops and hall.audio_state['playing'] is None,
          'stop reaches both: %s %r' % (code, out))
    code, data, _h = fetch(hall, p5)
    check(code == 404 and call('/api/audio/status', session=S)[1].get('siren') is False, 'stopped: its URL spent')
    code, out = audio({'action': 'volume', 'gw': GW1, 'volume': 35})
    check(code == 200 and hall.audio_volumes[-1] == 35, 'the volume: %s %r' % (code, out))
    code, out = audio({'action': 'volume', 'gw': GW1, 'volume': 135})
    check(code == 400, 'a volume past 100: %s' % code)
    code, out = audio({'action': 'play', 'sound': 'b-nothing', 'gateways': [GW1]})
    check(code == 400, 'no such sound: %s %r' % (code, out))
    code, out = audio({'action': 'play', 'sound': 'b-ping', 'gateways': ['ffffffffffff']})
    check(code == 400, 'no such gateway: %s %r' % (code, out))
    check(any('owner plays "Notification ping" on Hall gateway, Garage gateway (important, once)' in x for x in LOG),
          'the play logged with who: %r' % [x for x in LOG if 'audio' in x][-5:])

    print('capture: chunks signed with the gateway\'s key')
    code, out = audio({'action': 'capture', 'gw': GW2, 'seconds': 5})
    cap = dict(garage.audio_captures[-1]) if garage.audio_captures else {}
    check(code == 200 and cap.get('seconds') == 5 and cap.get('live') is False and '/index.php?api=audio-chunk&t=' in cap.get('url', '')
          and cap.get('id') == out.get('id'), 'the gateway told: %s %r %r' % (code, out, cap))
    pcm = struct.pack('<4000h', *[int(8000 * math.sin(i / 5.0)) for i in range(4000)])
    code, out = chunk(garage, cap, 0, pcm)
    check(code == 200 and out.get('next') == 1, 'chunk 0: %s %r' % (code, out))
    code, out = chunk(garage, cap, 0, pcm)
    check(code == 200 and out.get('dup'), 'chunk 0 again: a duplicate, taken once: %s %r' % (code, out))
    code, out = chunk(garage, cap, 5, pcm)
    check(code == 409 and out.get('expect') == 1, 'out of order: %s %r' % (code, out))
    code, out = chunk(garage, cap, 1, pcm, key=b'not the key at all, thirty-two b')
    check(code == 401, 'a bad signature refused: %s %r' % (code, out))
    check(any('not signed with its key' in (e.get('detail') or '') for e in d.store.events(50, kind='security'))
          if hasattr(d.store, 'events') else True, 'the bad signature is a security event')
    code, out = chunk(hall, cap, 1, pcm)
    check(code == 403, 'another gateway\'s chunk refused: %s %r' % (code, out))
    code, out = chunk(garage, cap, 1, pcm, ts=int(time.time()) - 3600)
    check(code == 401, 'an old time refused: %s %r' % (code, out))
    code, out = chunk(garage, cap, 1, pcm[:1001])
    check(code == 400, 'an odd number of bytes refused: %s %r' % (code, out))
    code, out = chunk(garage, cap, 1, pcm, end=True)
    check(code == 200, 'the last chunk: %s %r' % (code, out))
    recs = call('/api/audio', session=S)[1].get('recordings') or []
    r0 = recs[0] if recs else {}
    check(r0.get('id') == cap['id'] and r0.get('gw') == GW2 and r0.get('gw_name') == 'Garage gateway' and r0.get('len_ms') == 500
          and r0.get('trigger') == 'manual' and r0.get('by') == 'owner' and len(r0.get('peaks') or []) == zigmon.AUDIO_PEAKS,
          'the recording: %r' % {k: v for k, v in r0.items() if k != 'peaks'})
    code, data, heads = call('/api/audio/recording?id=%s&dl=1' % cap['id'], session=S, raw=True)
    fmt = struct.unpack('<4sI4s4sIHHIIHH4sI', data[:44]) if len(data) >= 44 else None
    check(code == 200 and fmt and fmt[7] == 16000 and fmt[6] == 1 and fmt[12] == 16000 and data[44:] == pcm + pcm
          and 'attachment' in heads.get('Content-Disposition', ''), 'the WAV kept: %s %r' % (code, fmt))
    code, out = chunk(garage, cap, 2, pcm)
    check(code == 200 and out.get('stop') is True, 'a spent capture: told to stop: %s %r' % (code, out))

    print('live listening')
    code, out = audio({'action': 'capture', 'gw': GW1, 'seconds': 600, 'live': True, 'record': False})
    lcap = dict(hall.audio_captures[-1])
    check(code == 200 and lcap.get('live') is True, 'listen started: %s %r' % (code, out))
    code, got = call('/api/audio/live?gw=%s&after=0&wait=0' % GW1, session=S)
    check(code == 200 and got.get('idle') is False and not got.get('chunks'), 'nothing yet: %r' % got)
    for i in range(5):
        chunk(hall, lcap, i, pcm)
    code, got = call('/api/audio/live?gw=%s&after=0&wait=1' % GW1, session=S)
    check(code == 200 and [c['n'] for c in got.get('chunks') or []] == [3, 4, 5] and got.get('rate') == 16000
          and base64.b64decode(got['chunks'][0]['pcm']) == pcm and got.get('level') is not None and got.get('record') is False,
          'the newest pieces: %r' % {k: v for k, v in got.items() if k != 'chunks'})
    t0 = time.time()
    code, got = call('/api/audio/live?gw=%s&after=5&wait=1' % GW1, session=S)
    check(code == 200 and not got.get('chunks') and time.time() - t0 >= 0.9, 'a long poll that waits: %.2f' % (time.time() - t0))
    check(not (W / 'state' / 'audio' / 'rec' / (lcap['id'] + '.wav')).exists()
          and not (W / 'state' / 'audio' / 'rec' / (lcap['id'] + '.wav.part')).exists(), 'a listen is not recorded')
    stops = hall.audio_capture_stops
    d.audio_watch_once(time.time() + zigmon.AUDIO_LISTEN_S + 1)
    check(hall.audio_capture_stops == stops + 1 and call('/api/audio/live?gw=%s&wait=0' % GW1, session=S)[1].get('idle'),
          'nobody listening: stopped on the gateway')

    print('recordings: delete, and the sweep')
    code, out = audio({'action': 'rec_delete', 'id': cap['id']})
    check(code == 200 and not call('/api/audio', session=S)[1].get('recordings'), 'deleted: %s %r' % (code, out))
    old = {'id': 'r-0000000000aa', 'gw': GW2, 'gw_name': 'Garage gateway', 'trigger': 'rule', 'rule': 'PIR hall', 'by': '',
           'at': int(time.time()) - 31 * 86400, 'len_ms': 1000, 'bytes': 32044, 'peaks': [1] * 120}
    new = dict(old, id='r-0000000000bb', at=int(time.time()) - 29 * 86400)
    for m in (old, new):
        (W / 'state' / 'audio' / 'rec' / (m['id'] + '.json')).write_text(json.dumps(m))
        (W / 'state' / 'audio' / 'rec' / (m['id'] + '.wav')).write_bytes(zigmon.audio_wav_bytes(b'\x00\x00' * 16000, 16000))
    check(d.audio_sweep() == 1 and [m['id'] for m in d.audio_recordings()] == ['r-0000000000bb'], 'older than 30 days swept')
    zigmon.CONFIG['audio_recordings_days'] = 0
    check(d.audio_sweep() == 0, 'days 0: kept')
    zigmon.CONFIG['audio_recordings_days'] = 30
    code, out = audio({'action': 'rec_delete', 'id': '../../etc/passwd'})
    check(code == 400, 'a path is no recording: %s' % code)

    print('the rule actions')
    tg = {t['value']: t for t in json.loads(d.status_body()).get('switch_targets') or []}
    check('audio:*' in tg and 'audio:' + GW1 in tg and tg['audio:*']['kind'] == 'audio'
          and any(s['id'] == 'b-siren-wail' for s in tg['audio:*']['audio']['sounds']), 'audio targets offered: %r' % list(tg)[-4:])
    rules = [{'device': 'zigmon-test', 'key': 'occupancy', 'op': '==', 'value': 1, 'plug': 'audio:*',
              'do': 'sound:b-siren-wail;p=3;r=loop'},
             {'device': 'zigmon-test', 'key': 'occupancy', 'op': '==', 'value': 1, 'plug': 'audio:' + GW2 + ',' + GW1,
              'do': 'sound:B-PING;r=n2;v=50'},
             {'device': 'zigmon-test', 'key': 'occupancy', 'op': '==', 'value': 1, 'plug': 'audio:' + GW2, 'do': 'record:30'},
             {'device': 'zigmon-test', 'key': 'occupancy', 'op': '==', 'value': 0, 'plug': 'audio:*', 'do': 'stop-sound'},
             {'device': 'zigmon-test', 'key': 'occupancy', 'op': '==', 'value': 0, 'plug': 'audio:' + GW2, 'do': 'stop-record'}]
    try:
        clean = d._validate_rules(rules)
    except ValueError as e:
        clean = []
        check(False, 'the audio rules refused: %s' % e)
    check([(r['plug'], r['do']) for r in clean] == [('audio:*', 'sound:b-siren-wail;p=3;r=loop'),
                                                    ('audio:%s,%s' % (GW1, GW2), 'sound:b-ping;v=50;p=1;r=n2'),
                                                    ('audio:' + GW2, 'record:30'), ('audio:*', 'stop-sound'),
                                                    ('audio:' + GW2, 'stop-record')],
          'the rules as kept: %r' % [(r['plug'], r['do']) for r in clean])
    for badr, why in (({'do': 'sound:b-ping;p=9'}, 'priority 9'), ({'do': 'record:0'}, 'record 0'),
                      ({'do': 'sound:../x'}, 'a path for a sound'), ({'plug': 'audio:ffffffffffff'}, 'an unknown gateway')):
        r = dict(rules[0], **badr)
        try:
            d._validate_rules([r])
            check(False, 'accepted: ' + why)
        except ValueError:
            pass
    n1 = len(hall.audio_plays)
    d._fire_target(('audio', '*'), 'sound:b-siren-wail;p=3;r=loop', 'rule: PIR hall at night')
    check(until(lambda: len(hall.audio_plays) > n1 and garage.audio_plays[-1].get('priority') == 3, 5)
          and hall.audio_plays[-1].get('title') == 'Siren wail', 'the siren rule ran on both')
    check(until(lambda: any('rule: PIR hall at night plays "Siren wail"' in x for x in LOG), 3), 'logged with the rule')
    n2 = len(garage.audio_captures)
    d._fire_target(('audio', GW2), 'record:30', 'rule: PIR hall at night')
    check(until(lambda: len(garage.audio_captures) > n2, 5) and garage.audio_captures[-1]['seconds'] == 30,
          'the record rule asked for 30 s')
    rc = next((c for c in d._aud()['caps'].values() if c['gw'] == GW2), None)
    check(rc and rc['trigger'] == 'rule' and rc['rule'] == 'PIR hall at night' and rc['record'], 'its trigger kept: %r'
          % ({k: rc[k] for k in ('trigger', 'rule', 'record')} if rc else None))
    # (5.96.3) record until the PIR clears: the other rule ends the recording
    ncs = garage.audio_capture_stops
    d._fire_target(('audio', GW2), 'stop-record', 'rule: PIR hall clear')
    check(until(lambda: garage.audio_capture_stops > ncs, 5), 'stop-record ended the recording on the gateway')
    check(until(lambda: not any(c['gw'] == GW2 and not c['ended'] for c in d._aud()['caps'].values()), 5),
          'its capture ended in ZIGMon too')
    ns = len(hall.audio_stops)
    d._fire_target(('audio', '*'), 'stop-sound', 'rule: everybody home')
    check(until(lambda: len(hall.audio_stops) > ns, 5), 'the stop rule ran')
    check(d.target_label('audio:*') == 'every audio output' and 'Garage gateway' in d.target_label('audio:' + GW2),
          'the labels: %r' % d.target_label('audio:' + GW2))

    print('the desktop app: play, stop, the siren, listen - each granted')
    d.notifier_post({'action': 'enable'}, 'owner')
    plain = d.notifier_post({'action': 'create', 'name': 'Office PC', 'devices': []}, 'owner')['key']
    full = d.notifier_post({'action': 'create', 'name': 'Desk PC', 'devices': [], 'audio': {'play': True, 'siren': True, 'listen': True}},
                           'owner')['key']
    playonly = d.notifier_post({'action': 'create', 'name': 'Play PC', 'devices': [], 'audio': {'play': True}}, 'owner')['key']
    try:
        d.notifier_post({'action': 'create', 'name': 'Bad', 'devices': [], 'audio': {'shout': True}}, 'owner')
        check(False, 'an unknown audio permission taken')
    except ValueError:
        pass

    def ntf(which, key, body=None, q=''):
        return call('/api/notifier/' + which + q, body, headers={'X-Zigmon-Notifier': key})
    code, out = ntf('hello', plain)
    check(code == 200 and out.get('audio', {}).get('play') is False and out['audio'].get('ready') is False, 'hello without audio: %r' % out.get('audio'))
    code, out = ntf('audio', plain)
    check(code == 403 and out.get('allowed') is False, 'a key without audio refused: %s %r' % (code, out))
    code, out = ntf('audio/do', plain, {'action': 'siren', 'on': True})
    check(code == 403, 'a key without audio may not sound the siren: %s' % code)
    code, out = ntf('hello', full)
    check(out.get('audio') == {'play': True, 'siren': True, 'listen': True, 'on': True, 'ready': True}, 'hello with audio: %r' % out.get('audio'))
    code, out = ntf('audio', full)
    check(code == 200 and any(s['id'] == 'b-ping' for s in out.get('sounds') or []) and {g['id'] for g in out.get('gateways') or []} == {GW1, GW2}
          and not any('address' in g or 'key' in g for g in out['gateways']), 'the list for the app: %s %r' % (code, out))
    # (5.96.5) "play" alone never sounds the siren: not its sound at priority 1, not anything until stopped
    for ask in ({'sound': 'b-siren-wail', 'priority': 1}, {'sound': 'b-alarm', 'priority': 1, 'repeat': 'loop'}):
        code, out = ntf('audio/do', playonly, dict(ask, action='play', gateways=[GW1]))
        check(code == 403 and out.get('allowed') is False, 'play alone refused the siren %r: %s %r' % (ask, code, out))
    n1 = len(hall.audio_plays)
    code, out = ntf('audio/do', full, {'action': 'play', 'sound': 'b-doorbell', 'gateways': [GW1], 'priority': 2})
    check(code == 200 and len(hall.audio_plays) == n1 + 1 and hall.audio_plays[-1]['title'] == 'Doorbell chime', 'the app played: %s %r' % (code, out))
    check(any("desktop app 'Desk PC' plays \"Doorbell chime\"" in x for x in LOG), 'logged with the app\'s name')
    code, out = ntf('audio/do', full, {'action': 'siren', 'on': True})
    check(code == 200 and out.get('siren') is True and hall.audio_plays[-1].get('priority') == 3, 'the app sounded the siren: %r' % out)
    code, out = ntf('audio/do', full, {'action': 'siren', 'on': False})
    check(code == 200 and out.get('siren') is False, 'and stopped it: %r' % out)
    d.audio_capture_stop(GW2)
    nc = len(garage.audio_captures)
    code, out = ntf('audio/live', full, q='?gw=%s&after=0' % GW2)
    check(code == 200 and len(garage.audio_captures) == nc + 1 and garage.audio_captures[-1]['live'] is True, 'the app listens: %s %r' % (code, out))
    lc = dict(garage.audio_captures[-1])
    chunk(garage, lc, 0, pcm)
    code, out = ntf('audio/live', full, q='?gw=%s&after=0' % GW2)
    check(code == 200 and out.get('chunks') and out['chunks'][0]['n'] == 1, 'the app hears the pieces: %r' % {k: v for k, v in out.items() if k != 'chunks'})
    code, out = ntf('audio/do', full, {'action': 'listen_stop', 'gw': GW2})
    check(code == 200, 'the app stopped listening: %s %r' % (code, out))

    print('the Stream Deck: the siren, stop, each sound - under "audio", held')
    caps = d.deck_default_caps()
    check(caps['audio'] == {'on': False, 'all': False, 'targets': [], 'hold': True}, 'off and held by default: %r' % caps.get('audio'))
    items = {i['id']: i for i in d.deck_items(fresh=True)}
    check(items.get('audio:siren', {}).get('cap') == 'audio' and items['audio:siren']['actions'] == ['toggle', 'on', 'off']
          and 'audio:stop' in items and 'audio:sound:b-ping' in items and items['audio:sound:b-ping']['kind'] == 'scene',
          'the deck items: %r' % [k for k in items if k.startswith('audio')])
    check(not d.deck_allowed(caps, items['audio:siren']), 'not allowed to a deck not granted it')
    inst = {'id': 'abcdef012345', 'name': 'Test deck', 'caps': dict(caps, audio={'on': True, 'all': True, 'targets': [], 'hold': True})}
    mine = {'id': 'DECK1', 'type': 0, 'approved': True}
    n2 = len(hall.audio_plays)
    code, out = d._deck_audio_do(inst, mine, items['audio:sound:b-ping'], 'on', {'outputs': [GW1]})
    check(code == 200 and len(hall.audio_plays) == n2 + 1 and hall.audio_plays[-1]['title'] == 'Notification ping', 'the deck played: %s %r' % (code, out))
    code, out = d._deck_audio_do(inst, mine, items['audio:siren'], 'toggle', {})
    check(code == 200 and d.audio_siren_on() and garage.audio_plays[-1]['priority'] == 3, 'the deck sounded the siren: %s %r' % (code, out))
    code, out = d._deck_audio_do(inst, mine, items['audio:stop'], 'on', {})
    check(code == 200 and not d.audio_siren_on(), 'the deck stopped it: %s %r' % (code, out))

    print('switched off: closed at once')
    d.save_config_overrides({'audio': 0})
    check(not d._aud()['caps'] and not d._aud()['tokens'], 'off: no capture, no token left')
    code, out = call('/api/audio/fetch?t=' + 'x' * 32, raw=True)[:2]
    check(code == 404, 'off: nothing fetched')
finally:
    for g in (hall, garage):
        try:
            g.stop()
        except Exception:                                   # noqa: BLE001
            pass
    api.stop() if hasattr(api, 'stop') else None

print('%d failed: %r' % (len(bad), bad) if bad else 'all passed')
sys.exit(1 if bad else 0)
