#!/usr/bin/env python3
"""(5.93.2, gateway 1.15.1) The Raspberry Pi gateway's Bluetooth devices on its Audio page: the real Linux program
against a fake bluetoothctl (test/fake_bluetoothctl.py: a speaker, a phone, a headset that sends no name, an LE device
with a changing address).

  * a speaker paired in BlueZ and switched off is listed, with its state (Not connected), BlueZ holding it;
  * Connect now (bt_connect) connects it in the background (the status says which one while it runs), its battery
    shows; Disconnect (bt_disconnect) lets it go, the pairing kept;
  * a busy chip: bluetoothctl's list slower than its timeout gives the last good list (stale), never "nothing paired";
  * a device this module paired that BlueZ then lost (a bond not kept) is still listed, as "lost"; Connect now pairs it
    again; Forget takes it off both lists;
  * the scan: the headset that sends no name keeps the signal it was heard at (BlueZ drops RSSI once the discovery
    ends), the LE device is marked random (hidden under "audio only"), kinds from BlueZ's icon;
  * the page (Playwright): the paired speaker as a card with its state pill, Connect now, Forget; Nearby without the
    paired one, audio devices first, the LE device hidden until "Audio devices only" is off, signal bars lit; Connect
    now turns the pill to Connected; desktop and phone width without overflow; screenshots (H_SHOTS=dir).

    TMPDIR=/tmp/claude-0/esptmp python3 test/review5931_pi_bt_devices.py < /dev/null

Fails before 1.15.1: no state / bt_connect / random / kept RSSI, a slow list empties, a lost pairing vanishes.
Port 25966 (the gateway). Every name and address is made up.
"""
import http.cookiejar
import json
import os
import shutil
import ssl
import subprocess
import sys
import tempfile
import threading
import time
import urllib.request
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent
W = Path(tempfile.mkdtemp(prefix='zigmon-pibt-'))
GW = 25966
SPK, PHONE, HS, LE = 'AA:BB:CC:11:22:33', '11:22:33:44:55:66', 'CC:DD:EE:00:00:01', '5A:6B:7C:8D:9E:AF'
SHOTS = os.environ.get('H_SHOTS')
bad = []


def check(ok, what):
    if not ok:
        bad.append(what)
        print('  FAILED: ' + what)
    else:
        print('  ok      ' + what.split(':')[0])
    return ok


def until(fn, secs=10.0, step=0.15):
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

fakebin = W / 'bin'
fakebin.mkdir()
shutil.copy(HERE / 'test' / 'fake_bluetoothctl.py', fakebin / 'bluetoothctl')
(fakebin / 'bluetoothctl').chmod(0o755)
BT = W / 'bt.json'
# the speaker paired (and trusted) in BlueZ before, switched off now
BT.write_text(json.dumps({'paired': [SPK], 'trusted': [SPK], 'connected': [], 'seen': False}))
(W / 'sink').mkdir()
env = dict(os.environ, ZGW_DATA=str(W / 'gw'), ZGW_HTTPS_PORT=str(GW), ZGW_HTTP_PORT='0', ZGW_AUDIO_SINK=str(W / 'sink'),
           ZGW_ACT_LED=str(W / 'noled'), ZGW_MAC_SALT='review5931', PATH=str(fakebin) + ':' + os.environ['PATH'],
           FAKE_BT_STATE=str(BT), FAKE_BT_LOG=str(W / 'bt.log'), FAKE_BT_SCAN_S='4')
proc = subprocess.Popen([BIN], stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, env=env)
OUT = []
threading.Thread(target=lambda: [OUT.append(ln.decode(errors='replace')) for ln in proc.stdout], daemon=True).start()


def out():
    return ''.join(OUT)


ctx = ssl.create_default_context()
ctx.check_hostname = False
ctx.verify_mode = ssl.CERT_NONE
jar = http.cookiejar.CookieJar()
op = urllib.request.build_opener(urllib.request.HTTPSHandler(context=ctx), urllib.request.HTTPCookieProcessor(jar))
CSRF = ['x']


def web(path, body=None, timeout=40):
    q = urllib.request.Request('https://127.0.0.1:%d/api%s' % (GW, path), data=None if body is None else json.dumps(body).encode(),
                               headers={'Content-Type': 'application/json', 'X-Gw-Csrf': CSRF[0]}, method='GET' if body is None else 'POST')
    try:
        with op.open(q, timeout=timeout) as x:
            return x.status, json.loads(x.read() or b'{}')
    except urllib.error.HTTPError as e:
        return e.code, json.loads(e.read() or b'{}')


def bt():
    return json.loads(BT.read_text())


def bt_set(**kw):
    s = bt()
    s.update(kw)
    BT.write_text(json.dumps(s))


def status():
    return web('/m/audio/x/status')[1]


def paired():
    return {p['mac']: p for p in (web('/m/audio/x/bt_paired')[1].get('paired') or [])}


def idle():
    return until(lambda: (lambda s: s if not s.get('bt_busy') and not s.get('pairing') else None)(status()), 30)


try:
    check(until(lambda: 'ZIGMon Gateway CLI' in out(), 15), 'no start: ' + out()[-500:])
    code, s = web('/setup', {'password': 'admin pass 12'})
    CSRF[0] = s.get('csrf') or 'x'
    code, _ = web('/m/audio/enabled', {'enabled': True})
    check(code == 200, 'audio on: %s' % code)
    until(lambda: status().get('caps'), 10)

    print('a paired speaker, switched off')
    p = until(lambda: paired().get(SPK), 15) or {}
    check(p.get('name') == 'Kitchen Speaker' and p.get('state') == 'paired' and p.get('connected') is False and p.get('bluez') is True
          and p.get('icon') == 'audio-card' and p.get('audio') is True, 'listed while off, with its state: %r' % p)

    print('Connect now, Disconnect')
    code, r = web('/m/audio/x/bt_connect', {'mac': SPK})
    check(code == 202, 'bt_connect: %s %r' % (code, r))
    idle()
    p = until(lambda: (lambda x: x if x.get('connected') else None)(paired().get(SPK, {})), 15) or {}
    check(p.get('state') == 'connected' and p.get('battery') == 80, 'connected, its battery: %r' % p)
    check(SPK in bt()['connected'], 'BlueZ connected it')
    # its sound goes to the speaker's bluez-alsa device (Sounds to: Bluetooth, the default)
    web('/m/audio/settings', {'role': 'speaker', 'output': 'bluetooth'})
    dev = W / 'sink' / ('bluealsa_DEV_%s_PROFILE_a2dp.raw' % SPK.replace(':', '_'))
    web('/m/audio/x/test', {})
    check(until(lambda: dev.exists() and dev.stat().st_size > 4000, 15), 'the test sound reaches the speaker\'s bluez-alsa device')
    until(lambda: not status().get('playing'), 15)

    def audio_level():
        return next((m.get('overview') or {} for m in web('/modules')[1].get('modules') or [] if m.get('id') == 'audio'), {})

    check(until(lambda: (status().get('peer') or {}).get('connected') and audio_level().get('level') == 'ok', 20),
          'connected: the module\'s dot ok: %r' % audio_level())
    # a busy chip: "info" slower than the old 5 s - the 15 s look must not turn a playing speaker into "not connected"
    (Path(str(BT) + '.slowinfo')).write_text('7')
    time.sleep(24)
    lv, peer = audio_level(), status().get('peer') or {}
    os.unlink(str(BT) + '.slowinfo')
    check(lv.get('level') == 'ok' and peer.get('connected') is True and '(connected)' in (lv.get('text') or ''),
          'a slow BlueZ: still connected, the dot ok: %r %r' % (lv, peer))
    code, r = web('/m/audio/x/bt_disconnect', {'mac': SPK})
    check(code == 202, 'bt_disconnect: %s %r' % (code, r))
    idle()
    p = until(lambda: (lambda x: x if x.get('connected') is False else None)(paired().get(SPK, {})), 15) or {}
    check(p.get('state') == 'paired' and SPK in bt()['paired'] and SPK not in bt()['connected'], 'disconnected, still paired: %r' % p)
    # Connect now on one that does not answer: a clear reason, on its card
    bt_set(off={SPK: True})
    web('/m/audio/x/bt_connect', {'mac': SPK})
    st = idle() or {}
    e = st.get('bt_busy_error') or {}
    check(e.get('mac') == SPK and 'did not connect' in (e.get('error') or ''), 'a speaker that does not answer, said: %r' % e)
    bt_set(off={})

    print('a busy chip: the list slower than its timeout')
    paired()                                                 # a good list read
    time.sleep(10.5)                                         # the 10 s cache over
    (Path(str(BT) + '.slowlist')).write_text('13')
    t0 = time.time()
    code, d = web('/m/audio/x/bt_paired', timeout=60)
    took = time.time() - t0
    os.unlink(str(BT) + '.slowlist')
    macs = [x['mac'] for x in d.get('paired') or []]
    check(code == 200 and SPK in macs and d.get('stale') is True, 'the last good list, marked stale (%.1f s): %r' % (took, d))

    print('a pairing BlueZ lost')
    code, _ = web('/m/audio/x/bt_pair', {'mac': SPK})        # Use: paired by this module, remembered
    idle()
    check((status().get('peer') or {}).get('connected') is True, 'used: connected')
    bt_set(paired=[], trusted=[], connected=[])              # bluetoothd restarted without the bond
    p = until(lambda: (lambda x: x if x.get('state') == 'lost' else None)(paired().get(SPK, {})), 25) or {}
    check(p.get('bluez') is False and p.get('name') == 'Kitchen Speaker' and p.get('target') is True, 'still listed, as lost: %r' % p)
    web('/m/audio/x/bt_connect', {'mac': SPK})               # Pair again
    idle()
    p = until(lambda: (lambda x: x if x.get('bluez') else None)(paired().get(SPK, {})), 20) or {}
    check(SPK in bt()['paired'] and p.get('state') in ('connected', 'paired'), 'paired again: %r' % p)

    print('the scan')
    web('/m/audio/x/bt_scan', {})
    found = until(lambda: (lambda x: x if not x.get('running') and x.get('found') else None)(web('/m/audio/x/bt_scan')[1]), 30) or {}
    f = {x['mac']: x for x in found.get('found') or []}
    check(f.get(HS, {}).get('rssi') == -71 and f[HS].get('audio') is True and f[HS].get('icon') == 'audio-headset' and f[HS].get('name') == '',
          'the nameless headset keeps its signal: %r' % f.get(HS))
    check(f.get(LE, {}).get('random') is True and f[LE].get('audio') is False and f.get(SPK, {}).get('random') is False,
          'the LE device marked random: %r' % f.get(LE))
    check(f.get(PHONE, {}).get('icon') == 'phone', 'kinds from the icon')

    print('the page')
    bt_set(connected=[])                                     # the speaker off again
    time.sleep(10.5)                                         # the paired list's 10 s cache over
    (W / 'page.js').write_text((HERE / 'test' / 'review5931_pi_bt_devices_ui.js').read_text())
    cookies = [{'name': c.name, 'value': c.value, 'domain': '127.0.0.1', 'path': '/', 'secure': True} for c in jar]
    cfg = {'base': 'https://127.0.0.1:%d' % GW, 'cookies': cookies, 'shots': SHOTS or '', 'spkName': 'Kitchen Speaker',
           'le': LE, 'hs': HS, 'phone': PHONE}
    got = subprocess.run(['node', str(W / 'page.js')], capture_output=True, text=True, timeout=600, cwd=str(W),
                         env=dict(os.environ, H_CFG=json.dumps(cfg)))
    try:
        res = json.loads(got.stdout.strip().splitlines()[-1])
    except (ValueError, IndexError):
        res = {'bad': ['the page script: ' + (got.stdout + got.stderr)[-1500:]], 'checked': 0}
    for x in res['bad']:
        check(False, 'page: ' + x)
    check(res['checked'] >= 10, 'the page: %d checks' % res['checked'])

    print('Forget')
    web('/m/audio/x/bt_forget', {'mac': SPK})
    p = until(lambda: SPK not in paired() and True, 15)
    check(p and SPK not in bt()['paired'], 'forgotten: off both lists')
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
shutil.rmtree(W, ignore_errors=True)
print('review5931_pi_bt_devices: all good')
