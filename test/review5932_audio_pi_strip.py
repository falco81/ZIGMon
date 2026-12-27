#!/usr/bin/env python3
"""(5.93.2) ZIGMon's Audio tab and a Raspberry Pi gateway (BlueZ; a fake one, test/mockesp.py audio='pi'):

  * the daemon passes the Pi's output (bluetooth / dac / both), whether a speaker is set, and whether it is connected;
  * the strip names what it plays to - the Bluetooth speaker by name, "Connected" / "Not connected" - not "I2S
    amplifier" and "Wired"; the HAT's DAC as "Pirate Audio headphones";
  * a sound ZIGMon sent that the gateway does not play (a speaker that went away): after a few seconds the strip says
    NOT PLAYING and why (the speaker not connected), not a progress bar running for nothing; desktop and phone width.

    TMPDIR=/tmp/claude-0/esptmp python3 test/review5932_audio_pi_strip.py < /dev/null

Fails before 5.93.2 ("I2S out", "Wired", the progress bar). Ports 25975 (the API), 25976 (php -S), 25977 (the fake
gateway). Every name is made up.
"""
import json
import os
import shutil
import socket
import subprocess
import sys
import tempfile
import time
import urllib.request
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(HERE / 'test'))
W = Path(tempfile.mkdtemp(prefix='zigmon-audpi-'))
API_PORT, PHP_PORT, P1 = 25975, 25976, 25977
G1 = 'b8a1c3d4e5f7'
bad = []


def check(ok, what):
    if not ok:
        bad.append(what)
        print('  FAILED: ' + what)
    else:
        print('  ok      ' + what.split(':')[0])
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


sys.argv = ['zigmon']
sys.path.insert(0, str(HERE))
import zigmon                                               # noqa: E402
import mockesp                                              # noqa: E402

zigmon.log = lambda *a, **k: None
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
api = zigmon.ApiServer(d)
api.start()
time.sleep(0.3)
pi = mockesp.FakeGateway(P1, name='Pi gateway', gw_id=G1, fw='1.15.1', model='linux', board='rpi-zero2w', audio='pi', led=False).start()
node_path = subprocess.run(['npm', 'root', '-g'], capture_output=True, text=True).stdout.strip()
shots = os.environ.get('H_SHOTS', '')
php = None


def call(path, body=None, session=None):
    h = {'X-Zigmon-Token': d.token, 'Content-Type': 'application/json', 'X-Zigmon-Client': '192.168.40.10'}
    if session:
        h['X-Zigmon-Session'] = session
    req = urllib.request.Request('http://127.0.0.1:%d%s' % (API_PORT, path), headers=h,
                                 data=None if body is None else json.dumps(body).encode(), method='GET' if body is None else 'POST')
    try:
        with urllib.request.urlopen(req, timeout=60) as r:
            return r.status, json.loads(r.read() or b'{}')
    except urllib.error.HTTPError as e:
        return e.code, json.loads(e.read() or b'{}')


def page(stage):
    cfg = {'base': 'http://127.0.0.1:%d' % PHP_PORT, 'stage': stage, 'gw': G1}
    try:
        got = subprocess.run(['node', str(W / 'page.js')], capture_output=True, text=True, timeout=240, cwd=str(W), stdin=subprocess.DEVNULL,
                             env=dict(os.environ, NODE_PATH=node_path, H_CFG=json.dumps(cfg), H_SHOTS=shots))
    except subprocess.TimeoutExpired as e:
        check(False, '%s: the page script hung: %s' % (stage, ((e.stdout or b'') + (e.stderr or b'')).decode(errors='replace')[-1500:]))
        return
    try:
        res = json.loads((got.stdout.strip().splitlines() or ['{}'])[-1])
    except ValueError:
        res = {'bad': ['the page script: ' + (got.stdout + got.stderr)[-2500:]]}
    for b in res.get('bad') or []:
        check(False, '%s: %s' % (stage, b))
    check(res.get('checked', 0) >= 3, '%s: %d page checks' % (stage, res.get('checked', 0)))


try:
    d.account_add('owner', 'admin', 'owner pass 12', must_change=False, quiet=True)
    S = call('/api/auth/login', {'name': 'owner', 'password': 'owner pass 12'})[1].get('token') or ''
    code, out = call('/api/esp', {'action': 'pair', 'address': '127.0.0.1:%d' % P1, 'code': pi.new_code(),
                                  'fingerprint': pi.fingerprint, 'confirmed': True, 'name': 'Pi gateway'}, S)
    check(code == 200, 'pairing: %s %r' % (code, out))
    call('/api/esp', {'action': 'detect', 'id': G1}, S)
    check(until(lambda: len(d.audio_rows()) == 1 and d._esp_rt_of(G1).get('online'), 20), 'the Pi is an audio gateway, online')
    d.save_config_overrides({'audio': 1})

    print('the daemon')
    v = until(lambda: (lambda x: x if x and x[0].get('state') else None)(d.audio_status_view(fresh=True)['gateways']), 15) or [{}]
    g = v[0]
    check(g.get('caps', {}).get('bluez') is True and g.get('output') == 'bluetooth' and g.get('bt_target') is True
          and (g.get('peer') or {}).get('connected') is True and (g.get('peer') or {}).get('name') == 'Fake Pi speaker',
          'the Pi\'s output, speaker, connection: %r' % {k: g.get(k) for k in ('caps', 'output', 'bt_target', 'peer')})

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
    if not node_path or not (Path(node_path) / 'playwright').exists():
        check(False, 'no playwright here')
        raise SystemExit
    (W / 'page.js').write_text((HERE / 'test' / 'review5932_audio_pi_strip.js').read_text())

    print('connected')
    page('connected')
    print('the HAT\'s headphones')
    pi.audio_state['output'] = 'dac'
    page('dac')
    pi.audio_state['output'] = 'bluetooth'
    print('the speaker gone, a sound sent')
    pi.audio_peer['connected'] = False
    pi.audio_deaf = True
    pi.audio_state['last_error'] = ''
    res = d.audio_siren(True, [G1], origin='the test')     # the siren: it loops until stopped
    check((res.get('results') or {}).get(G1) == 'ok', 'sent: %r' % res)
    page('unheard')
finally:
    if php:
        php.terminate()
    pi.stop()

if bad:
    print('%d check(s) FAILED' % len(bad))
    sys.exit(1)
shutil.rmtree(W, ignore_errors=True)
print('review5932_audio_pi_strip: all good')
