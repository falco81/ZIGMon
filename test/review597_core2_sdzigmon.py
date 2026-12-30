#!/usr/bin/env python3
"""(esp32 sdcard 1.1.0, PROTOCOL.md 29) A Core2's microSD card in ZIGMon, against a fake gateway (test/mockesp.py):

  * the gateway's device sheet: the card (sd_info: mounted, its use, its partition, label), every folder (sd_list), a new
    folder, an upload from the browser through ZIGMon in 16 KB pieces (base64 to ZIGMon, raw and signed to the gateway;
    a piece out of order answered with where the card is), a download streamed through ZIGMon (GET /api/esp/sdfile:
    the gateway read in 12 KB pieces, the same bytes, a safe file name), rename / move, delete (a folder with everything
    in it only when asked), Format only with FORMAT typed; paths with ".." refused here before the gateway is asked;
    an administrator's only (a read-only account refused, the download too);
  * the Audio tab: the recordings the gateway keeps on its card listed with it (sd files, dir rec); "Copy to ZIGMon"
    reads one into ZIGMon's recordings (a normal recording then: 16 kHz WAV, its length, trigger "card", played by
    /api/audio/recording); deleted from the card from the tape log;
  * the page (web/index.php through php -S, test/review597_core2_sdzigmon.js): the sheet's microSD card section, the
    tape log's "On the card" rows with Copy to ZIGMon.

    python3 test/review597_core2_sdzigmon.py < /dev/null

Fails before esp32 sdcard 1.1.0 / ZIGMon's microSD card section. Ports 25970 (the API), 25971 (the fake gateway),
25972 (php -S). Names made up.
"""
import base64
import calendar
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
import wave
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(HERE / 'test'))
sys.path.insert(0, str(HERE))
W = Path(tempfile.mkdtemp(prefix='zigmon-c2sdz-'))
API_PORT, GW_PORT, PHP_PORT = 25970, 25971, 25972
GW = 'c2c2c2c2c2e1'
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
d.__dict__['_deck_render'] = zigmon.DeckRender(node=str(W / 'no-node-here'))
api = zigmon.ApiServer(d)
api.start()
time.sleep(0.3)
gw = mockesp.FakeGateway(GW_PORT, name='Hall Core2', gw_id=GW, fw='1.16.0', model='esp32', board='m5stack-core2', audio='core2')
gw.start()


def call(path, body=None, session=None, raw=False):
    h = {'X-Zigmon-Token': d.token, 'Content-Type': 'application/json', 'X-Zigmon-Client': '192.168.41.10'}
    if session:
        h['X-Zigmon-Session'] = session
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


try:
    d.account_add('owner', 'admin', 'owner pass 12', must_change=False, quiet=True)
    d.account_add('reader', 'viewer', 'reader pass 12', must_change=False, quiet=True)
    S = call('/api/auth/login', {'name': 'owner', 'password': 'owner pass 12'})[1].get('token') or ''
    R = call('/api/auth/login', {'name': 'reader', 'password': 'reader pass 12'})[1].get('token') or ''
    check(bool(S) and bool(R), 'signed in')
    code, out = call('/api/esp', {'action': 'pair', 'address': '127.0.0.1:%d' % GW_PORT, 'code': gw.new_code(),
                                  'fingerprint': gw.fingerprint, 'confirmed': True, 'name': 'Hall Core2'}, S)
    check(code == 200, 'paired: %s %r' % (code, out))
    call('/api/esp', {'action': 'detect', 'id': GW}, S)
    check(until(lambda: d._esp_rt_of(GW).get('online'), 20), 'online')

    print('the card in the gateway\'s sheet')
    code, info = call('/api/esp', {'action': 'sd_info', 'id': GW}, S)
    c, lay = info.get('card') or {}, info.get('layout') or {}
    check(code == 200 and c.get('mounted') is True and c.get('fs') == 'FAT32' and c.get('total') and 'gateways' not in info,
          'sd_info: mounted, FAT32, its use, no whole view: %s %r' % (code, info))
    check(lay.get('table') == 'mbr' and (lay.get('parts') or [{}])[0].get('name') == 'FAT32' and lay.get('label') == 'CORE2',
          'its partition and label: %r' % lay)
    code, out = call('/api/esp', {'action': 'sd_info', 'id': GW}, R)
    check(code == 403, 'a read-only account refused: %s %r' % (code, out))
    code, ls = call('/api/esp', {'action': 'sd_list', 'id': GW, 'path': '/'}, S)
    names = sorted((e['name'], e['dir']) for e in ls.get('entries') or [])
    check(code == 200 and ('photos', True) in names and ('notes.txt', False) in names and ('rec', True) in names,
          'the root listed: %r' % names)
    n = len(gw.sd_calls)
    for bad_path in ('/../etc', '/a/../b', '/a\\b', '/a:b', '/x.'):
        code, out = call('/api/esp', {'action': 'sd_list', 'id': GW, 'path': bad_path}, S)
        check(code == 400, 'refused here: %r -> %s %r' % (bad_path, code, out))
    check(len(gw.sd_calls) == n, 'the gateway not asked for a refused path')
    code, out = call('/api/esp', {'action': 'sd_mkdir', 'id': GW, 'path': '/photos/Holiday 2026'}, S)
    check(code == 200 and gw.sd_fs.get('/photos/Holiday 2026', {}).get('dir') is True, 'a new folder: %s %r' % (code, out))

    print('an upload through ZIGMon')
    data = bytes((i * 13) & 255 for i in range(40000))
    pieces = []
    for off in range(0, len(data), 16384):
        part = data[off:off + 16384]
        code, out = call('/api/esp', {'action': 'sd_upload', 'id': GW, 'path': '/photos/Holiday 2026/clip one.bin', 'offset': off,
                                      'total': len(data), 'data': base64.b64encode(part).decode()}, S)
        pieces.append((code, out.get('got'), out.get('done')))
    check([p[0] for p in pieces] == [200, 200, 200] and pieces[-1][2] is True, 'three pieces, done: %r' % pieces)
    ups = [x for x in gw.sd_calls if x[1] == '/upload']
    check(len(ups) == 3 and all(u[2]['n'] <= 16384 for u in ups) and 'path=%2Fphotos%2FHoliday%202026%2Fclip%20one.bin' in ups[0][2]['q'],
          'raw, signed, the path url-encoded: %r' % ups)
    check(gw.sd_fs.get('/photos/Holiday 2026/clip one.bin', {}).get('data') == data, 'the same bytes on the card')
    code, out = call('/api/esp', {'action': 'sd_upload', 'id': GW, 'path': '/notes2.txt', 'offset': 0, 'total': 20000,
                                  'data': base64.b64encode(b'x' * 10000).decode()}, S)
    code, out = call('/api/esp', {'action': 'sd_upload', 'id': GW, 'path': '/notes2.txt', 'offset': 15000, 'total': 20000,
                                  'data': base64.b64encode(b'y' * 5000).decode()}, S)
    check(code == 200 and out.get('ok') is False and out.get('have') == 10000, 'a piece out of order: where the card is: %s %r' % (code, out))
    code, out = call('/api/esp', {'action': 'sd_upload', 'id': GW, 'path': '/big.bin', 'offset': 0, 'total': 30000,
                                  'data': base64.b64encode(b'z' * 20000).decode()}, S)
    check(code == 400, 'a piece over 16 KB refused here: %s %r' % (code, out))

    print('a download streamed through ZIGMon')
    n = len(gw.sd_calls)
    code, body, heads = call('/api/esp/sdfile?id=%s&path=%s&dl=1' % (GW, urllib.request.quote('/photos/Holiday 2026/clip one.bin', safe='')), session=S, raw=True)
    reads = [x for x in gw.sd_calls[n:] if x[1] == '/read']
    check(code == 200 and body == data, 'the same 40 000 bytes: %s %d' % (code, len(body)))
    check(len(reads) == 4 and all(r[2].get('length') == 12288 for r in reads), 'read in 12 KB pieces: %r' % [r[2] for r in reads])
    check(heads.get('Content-Disposition') == 'attachment; filename="clip-one.bin"' and heads.get('Content-Length') == '40000',
          'its name and length: %r' % heads)
    code, body, heads = call('/api/esp/sdfile?id=%s&path=%%2Frec%%2Frec-20261230-174502.wav' % GW, session=S, raw=True)
    check(code == 200 and heads.get('Content-Type') == 'audio/wav' and heads.get('Content-Disposition', '').startswith('inline') and body[:4] == b'RIFF',
          'a WAV inline (to hear in the page): %s %r' % (code, heads))
    code, body, heads = call('/api/esp/sdfile?id=%s&path=%%2Fnotes.txt' % GW, session=R, raw=True)
    check(code == 403, 'the download refused to a read-only account: %s' % code)
    code, body, heads = call('/api/esp/sdfile?id=%s&path=%%2Fnothing.bin' % GW, session=S, raw=True)
    check(code == 404, 'a file not there: %s %r' % (code, body[:100]))

    print('rename, move, delete, format')
    code, out = call('/api/esp', {'action': 'sd_rename', 'id': GW, 'path': '/photos/Holiday 2026/clip one.bin', 'to': '/rec/clip two.bin'}, S)
    check(code == 200 and '/rec/clip two.bin' in gw.sd_fs and '/photos/Holiday 2026/clip one.bin' not in gw.sd_fs, 'moved: %s %r' % (code, out))
    code, out = call('/api/esp', {'action': 'sd_delete', 'id': GW, 'path': '/photos'}, S)
    check(code == 409 and '/photos' in gw.sd_fs, 'a folder with something in it not deleted unless asked: %s %r' % (code, out))
    code, out = call('/api/esp', {'action': 'sd_delete', 'id': GW, 'path': '/photos', 'recursive': True}, S)
    check(code == 200 and not any(k.startswith('/photos') for k in gw.sd_fs), 'deleted with everything in it: %s %r' % (code, out))
    code, out = call('/api/esp', {'action': 'sd_delete', 'id': GW, 'path': '/'}, S)
    check(code == 400, 'the root never: %s %r' % (code, out))
    code, out = call('/api/esp', {'action': 'sd_format', 'id': GW, 'confirm': 'format'}, S)
    check(code == 400 and not gw.sd_fmt_at, 'no format without FORMAT: %s %r' % (code, out))

    print('the Audio tab: the card\'s recordings')
    row = d.esp_row(GW)
    st = d._aud()
    d._aud_status_refresh(row, wait=True)
    view = d.audio_gw_view(row).get('sd') or {}
    recs = [f for f in view.get('files') or [] if f['dir'] == 'rec']
    check([f['path'] for f in recs] == ['/rec/rec-20261230-174502.wav'], 'the recording on its card listed: %r' % recs)
    code, out = call('/api/audio', {'action': 'sd_copy', 'gw': GW, 'path': '/rec/rec-20261230-174502.wav'}, S)
    meta = (out or {}).get('recording') or {}
    check(code == 200 and meta.get('trigger') == 'card' and meta.get('gw') == GW and meta.get('len_ms') == 1500,
          'copied into ZIGMon: %s %r' % (code, {k: meta.get(k) for k in ('id', 'trigger', 'len_ms', 'at', 'gw')}))
    check(meta.get('at') == calendar.timegm(time.strptime('20261230174502', '%Y%m%d%H%M%S')), 'its time from its name (UTC): %r' % meta.get('at'))
    code, view2 = call('/api/audio', None, S)
    check(any(r.get('id') == meta.get('id') and r.get('trigger') == 'card' for r in (view2 or {}).get('recordings') or []),
          'an ordinary ZIGMon recording now')
    code, body, heads = call('/api/audio/recording?id=%s' % meta.get('id'), session=S, raw=True)
    ok_wav = False
    if code == 200:
        p = W / 'got.wav'
        p.write_bytes(body)
        with wave.open(str(p)) as w_:
            ok_wav = w_.getframerate() == 16000 and w_.getnchannels() == 1 and w_.getnframes() == 24000
    check(ok_wav, 'played from ZIGMon: 16 kHz mono, 1.5 s: %s' % code)
    code, out = call('/api/audio', {'action': 'sd_copy', 'gw': GW, 'path': '/zigmon/deck.bin'}, S)
    check(code == 400, 'only a WAV in /rec copied: %s %r' % (code, out))
    code, out = call('/api/audio', {'action': 'sd_copy', 'gw': GW, 'path': '/rec/../zigmon/deck.bin'}, S)
    check(code == 400, '.. refused: %s %r' % (code, out))

    node_path = subprocess.run(['npm', 'root', '-g'], capture_output=True, text=True).stdout.strip()
    if not node_path or not (Path(node_path) / 'playwright').exists() or not shutil.which('php'):
        print('(the page left out: no playwright or php)')
    else:
        print('the page')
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
            got = subprocess.run(['node', str(HERE / 'test' / 'review597_core2_sdzigmon.js')], capture_output=True, text=True,
                                 timeout=600, cwd=str(W), stdin=subprocess.DEVNULL,
                                 env=dict(os.environ, NODE_PATH=node_path, H_CFG=json.dumps({
                                     'base': 'http://127.0.0.1:%d' % PHP_PORT, 'shots': shots, 'gw': GW, 'password': 'owner pass 12'})))
            try:
                res = json.loads((got.stdout.strip().splitlines() or ['{}'])[-1])
            except ValueError:
                res = {'bad': ['the page script: ' + (got.stdout + got.stderr)[-1500:]]}
            for b_ in res.get('bad') or []:
                check(False, 'page: ' + b_)
            check(res.get('checked', 0) >= 12, 'the page checked too little: %r' % res.get('checked'))
            print('  %d page checks; screenshots in %s' % (res.get('checked', 0), shots))
        finally:
            php.terminate()
finally:
    try:
        gw.stop()
    except Exception:                                        # noqa: BLE001
        pass
    d.stop() if hasattr(d, 'stop') else None
    api.stop() if hasattr(api, 'stop') else None

print()
if bad:
    print('%d failed' % len(bad))
    sys.exit(1)
print('all good')
