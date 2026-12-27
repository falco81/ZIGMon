#!/usr/bin/env python3
"""(Pi) The audio module on the Raspberry Pi build (ALSA + BlueZ), the real program against ZIGMon's real code:

  * the module on: Linux's caps (bluez, the I2S paths through ALSA devices, no pins in its status or settings),
    "Sounds to" Bluetooth by default, Record from the Bluetooth headset;
  * Sounds to the DAC: ZIGMon plays a sound (audio_play: a signed one-use URL through ZIGMon's PHP road, the gateway
    fetches it) and its samples reach the DAC's ALSA device ("default": a file standing for it here, ZGW_AUDIO_SINK);
    the volume scales them;
  * Bluetooth through bluetoothctl (a fake one: a speaker and a phone nearby): Scan finds both, the speaker marked as
    audio; Pair pairs, trusts and connects it (the commands in that order), the status shows it connected and as the
    target, the paired list has it;
  * Sounds to both: the test sound reaches the DAC and the speaker's bluez-alsa device (bluealsa:DEV=<mac>,PROFILE=a2dp);
  * Forget: removed in BlueZ, no target; Sounds to Bluetooth then says no speaker is paired;
  * the microphone: Record from the sound card, the role Both: its level reaches the status (audio.level).

    python3 test/review593_pizero_audio.py < /dev/null

Ports 25940 (the API), 25941 (php -S), 25942 (the gateway). Every name and address is made up.
"""
import json
import math
import os
import re
import shutil
import socket
import struct
import subprocess
import sys
import tempfile
import threading
import time
import urllib.request
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent
W = Path(tempfile.mkdtemp(prefix='zigmon-piaud-'))
API_PORT, PHP_PORT, GW_PORT = 25940, 25941, 25942
SPK = 'AA:BB:CC:11:22:33'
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


print('the Linux build')
r = subprocess.run(['bash', str(HERE / 'esp32' / 'linux' / 'build.sh')], capture_output=True, text=True,
                   env=dict(os.environ, OUT=str(Path(os.environ.get('TMPDIR', '/tmp')) / 'zigmon-gw-linux-test')))
if not check(r.returncode == 0, 'build: ' + (r.stdout + r.stderr)[-1500:]):
    sys.exit(1)
BIN = r.stdout.strip().splitlines()[-1]

fakebin = W / 'bin'
fakebin.mkdir()
shutil.copy(HERE / 'test' / 'fake_bluetoothctl.py', fakebin / 'bluetoothctl')
(fakebin / 'bluetoothctl').chmod(0o755)
sink = W / 'sink'
sink.mkdir()
genv = dict(os.environ, ZGW_DATA=str(W / 'gw'), ZGW_HTTPS_PORT=str(GW_PORT), ZGW_HTTP_PORT='0', ZGW_AUDIO_SINK=str(sink),
            ZGW_MAC_SALT='review593a', PATH=str(fakebin) + ':' + os.environ['PATH'], FAKE_BT_STATE=str(W / 'bt.json'),
            FAKE_BT_LOG=str(W / 'bt.log'), ZGW_ACT_LED=str(W / 'noled'))
proc = subprocess.Popen([BIN], stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, env=genv)
OUT = []
threading.Thread(target=lambda: [OUT.append(l.decode(errors='replace')) for l in proc.stdout], daemon=True).start()


def out():
    return ''.join(OUT)


check(until(lambda: 'ZIGMon Gateway CLI' in out(), 15), 'the gateway did not start: ' + out()[-800:])
proc.stdin.write(b'pair\n')
proc.stdin.flush()
m = until(lambda: re.search(r'Pairing code:\s+(\d{6})', out()), 5)
CODE = m.group(1) if m else ''

sys.argv = ['zigmon']
sys.path.insert(0, str(HERE))
import zigmon                                               # noqa: E402

zigmon.log = lambda *a, **k: None
zigmon.load_config()
(W / 'state').mkdir()
zigmon.CONFIG.update({
    'db_file': str(W / 'z.db'), 'api_port': API_PORT, 'api_host': '127.0.0.1', 'token_file': str(W / 'token'),
    'pin': '', 'sensors': [], 'plugs': [], 'mqtt_host': '127.0.0.1', 'mqtt_port': 1, 'log_file': '',
    'state_dir': str(W / 'state'), 'debug': 0, 'blacklist': 0, 'public_view': False, 'heating_enforce': 'never'})
for k in ('audio', 'audio_recordings_days', 'audio_upload_max_mb', 'audio_url'):
    zigmon.CONFIG[k] = zigmon.DEFAULTS[k]
d = zigmon.Daemon()
d.notify = lambda *a, **k: None
api = zigmon.ApiServer(d)
api.start()
php = None


def call(path, body=None, session=None):
    h = {'X-Zigmon-Token': d.token, 'Content-Type': 'application/json', 'X-Zigmon-Client': '192.168.40.10'}
    if session:
        h['X-Zigmon-Session'] = session
    req = urllib.request.Request('http://127.0.0.1:%d%s' % (API_PORT, path), headers=h,
                                 data=None if body is None else json.dumps(body).encode(), method='GET' if body is None else 'POST')
    try:
        with urllib.request.urlopen(req, timeout=40) as rr:
            return rr.status, json.loads(rr.read() or b'{}')
    except urllib.error.HTTPError as e:
        return e.code, json.loads(e.read() or b'{}')


def raw(name):
    p = sink / name
    return p.read_bytes() if p.exists() else b''


def loud(data):
    if len(data) < 4000:
        return 0
    n = len(data) // 2
    s = struct.unpack('<%dh' % n, data[:n * 2])
    return max(abs(x) for x in s)


try:
    web = W / 'web'
    shutil.copytree(str(HERE / 'web'), str(web))
    t = (web / 'zigmon-api.php').read_text()
    t = t.replace("const ZIGMON_PORT  = 9849;", "const ZIGMON_PORT  = %d;" % API_PORT)
    t = t.replace("const ZIGMON_TOKEN = '/run/zigmon/api-token';", "const ZIGMON_TOKEN = '%s';" % (W / 'token'))
    (web / 'zigmon-api.php').write_text(t)
    (W / 'token').write_text(d.token)
    php = subprocess.Popen(['php', '-S', '127.0.0.1:%d' % PHP_PORT, '-t', str(web)], cwd=str(web), stdout=subprocess.DEVNULL,
                           stderr=subprocess.DEVNULL, stdin=subprocess.DEVNULL, env=dict(os.environ, PHP_CLI_SERVER_WORKERS='8'))
    until(lambda: socket.create_connection(('127.0.0.1', PHP_PORT), 0.2).close() or True, 10)
    d.save_config_overrides({'audio': 1, 'audio_url': 'http://127.0.0.1:%d' % PHP_PORT})
    d.account_add('owner', 'admin', 'owner pass 12', must_change=False, quiet=True)
    S = call('/api/auth/login', {'name': 'owner', 'password': 'owner pass 12'})[1].get('token') or ''
    ADDR = '127.0.0.1:%d' % GW_PORT
    code, pr = call('/api/esp', {'action': 'probe', 'address': ADDR}, S)
    code, po = call('/api/esp', {'action': 'pair', 'address': ADDR, 'code': CODE, 'fingerprint': pr.get('fingerprint'),
                                 'confirmed': True, 'name': 'Pi audio'}, S)
    GWID = po.get('id') or ''
    check(code == 200, 'pairing: %s %r' % (code, po))
    check(until(lambda: d._esp_rt_of(GWID).get('online'), 15), 'not online')

    print('the module on')
    d.esp_config_set(GWID, 'audio', {'enabled': True}, by='the test')
    call('/api/esp', {'action': 'detect', 'id': GWID}, S)
    row = until(lambda: next((x for x in d.audio_rows() if x['id'] == GWID), None), 10)
    check(row, 'the gateway is not an audio gateway in ZIGMon')

    def acall(method, path, body=None):
        return d._aud_call(d._aud_row(GWID), method, path, body)[1]

    def status():
        return acall('GET', 'status')

    st = until(lambda: status(), 10) or {}
    caps = st.get('caps') or {}
    check(caps.get('bluez') is True and caps.get('bt_classic') is False and caps.get('i2s_out') is True, 'the caps: %r' % caps)
    check(st.get('output') == 'bluetooth' and st.get('record_from') == 'bluetooth' and 'pins' not in st, 'the status: %r' %
          {k: st.get(k) for k in ('output', 'record_from', 'pins')})
    sch = json.dumps(d.esp_config_get(GWID) if hasattr(d, 'esp_config_get') else {})
    check('i2s_bclk' not in sch, 'a pin in the settings')

    print('Sounds to the DAC: a sound from ZIGMon')
    d.esp_config_set(GWID, 'audio', {'role': 'speaker', 'output': 'dac', 'volume': 80}, by='the test')
    res = d.audio_play('b-doorbell', [GWID], origin='the test')
    check((res.get('results') or {}).get(GWID) == 'ok', 'audio_play: %r' % res)
    check(until(lambda: loud(raw('default.raw')) > 3000, 20), 'the doorbell did not reach the DAC (%d bytes, %s)' %
          (len(raw('default.raw')), status().get('last_error')))
    until(lambda: not status().get('playing'), 20)

    print('(1.15.3) a server that keeps the connection open after the whole sound: no "stalled", the old problem cleared')
    HOLD = PHP_PORT + 3

    def hold_proxy():
        ls = socket.socket()
        ls.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        ls.bind(('127.0.0.1', HOLD))
        ls.listen(4)
        while True:
            c, _ = ls.accept()

            def one(c=c):
                req = b''
                while b'\r\n\r\n' not in req:
                    x = c.recv(4096)
                    if not x:
                        return
                    req += x
                up = socket.create_connection(('127.0.0.1', PHP_PORT))
                up.sendall(req)
                while True:
                    x = up.recv(65536)
                    if not x:
                        break
                    c.sendall(x)
                up.close()
                time.sleep(25)                        # the body is all there; the connection stays open
                c.close()
            threading.Thread(target=one, daemon=True).start()
    threading.Thread(target=hold_proxy, daemon=True).start()
    time.sleep(0.3)
    d.save_config_overrides({'audio_url': 'http://127.0.0.1:%d' % HOLD})
    before = len(raw('default.raw'))
    res = d.audio_play('b-ping', [GWID], origin='the test')
    check((res.get('results') or {}).get(GWID) == 'ok', 'audio_play through the holding server: %r' % res)
    t0 = time.time()
    check(until(lambda: len(raw('default.raw')) > before and not status().get('playing'), 20) and time.time() - t0 < 9,
          'the play ended with its sound, not at the timeout: %.1f s' % (time.time() - t0))
    check(not status().get('last_error'), 'no problem after a whole sound: %r' % status().get('last_error'))
    d.save_config_overrides({'audio_url': 'http://127.0.0.1:%d' % PHP_PORT})

    print('Bluetooth: scan, pair')
    acall('POST', 'bt/scan', {})
    found = until(lambda: (lambda x: x if not x.get('running') and x.get('found') else None)(
        acall('GET', 'bt/scan')), 25) or {}
    f = {x['mac']: x for x in found.get('found') or []}
    check(SPK in f and f[SPK]['audio'] is True and f[SPK]['name'] == 'Kitchen Speaker' and f.get('11:22:33:44:55:66', {}).get('audio') is False,
          'the scan: %r' % found)
    acall('POST', 'bt/pair', {'mac': SPK})
    st = until(lambda: (lambda s: s if (s.get('peer') or {}).get('connected') else None)(status()), 30) or {}
    check((st.get('bt_target') or '').upper() == SPK and (st.get('peer') or {}).get('name') == 'Kitchen Speaker', 'after pairing: %r' %
          {k: st.get(k) for k in ('bt_target', 'peer', 'last_error')})
    calls = [json.loads(l) for l in (W / 'bt.log').read_text().splitlines()]
    order = [c[-2] if len(c) >= 2 else c[0] for c in calls if any(w in c for w in ('pair', 'trust', 'connect'))]
    check(order[:3] == ['pair', 'trust', 'connect'], 'pair, trust, connect: %r' % order)
    pl = acall('GET', 'bt/paired')
    check(any(p['mac'] == SPK and p['target'] for p in pl.get('paired') or []), 'the paired list: %r' % pl)

    print('Sounds to both')
    d.esp_config_set(GWID, 'audio', {'output': 'both'}, by='the test')
    before = len(raw('default.raw'))
    bt_dev = 'bluealsa_DEV_%s_PROFILE_a2dp.raw' % SPK.replace(':', '_')
    acall('POST', 'test', {})
    check(until(lambda: loud(raw(bt_dev)) > 1000 and len(raw('default.raw')) > before + 4000, 15),
          'the test sound did not reach both: %s %d / %d' % (bt_dev, len(raw(bt_dev)), len(raw('default.raw')) - before))
    check(loud(raw(bt_dev)) > 1000, 'the speaker\'s device got silence')

    print('Forget')
    until(lambda: not status().get('playing'), 10)
    acall('POST', 'bt/forget', {'mac': SPK})
    st = status()
    check(st.get('bt_target') == '' and json.load(open(W / 'bt.json'))['paired'] == [], 'after Forget: %r' % st.get('bt_target'))
    d.esp_config_set(GWID, 'audio', {'output': 'bluetooth'}, by='the test')
    acall('POST', 'test', {})
    check(until(lambda: 'no Bluetooth speaker paired' in (status().get('last_error') or ''), 10), 'no speaker, said: %r' %
          status().get('last_error'))

    print('the microphone')
    tone = struct.pack('<%dh' % 64000, *[int(8000 * math.sin(i / 3.0)) for i in range(64000)])
    (sink / 'in.raw').write_bytes(tone)
    d.esp_config_set(GWID, 'audio', {'role': 'both', 'record_from': 'device'}, by='the test')
    lv = until(lambda: (lambda s: s.get('level_db') if s.get('level_db') is not None and s['level_db'] > -30 else None)(status()), 20)
    check(lv is not None, 'the microphone\'s level: %r' % status().get('level_db'))
finally:
    if php:
        php.terminate()
    proc.terminate()
    try:
        proc.wait(5)
    except Exception:                                       # noqa: BLE001
        proc.kill()

if bad:
    print(out()[-1500:])
    print('%d check(s) FAILED' % len(bad))
    sys.exit(1)
shutil.rmtree(W, ignore_errors=True)
print('review593_pizero_audio: all good')
