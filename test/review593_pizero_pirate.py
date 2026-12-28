#!/usr/bin/env python3
"""(Pi) The Pimoroni Pirate Audio HAT module (pirateaudio), the real program with the HAT faked (ZGW_PI_FAKE):

  * the root helper (esp32/linux/pi/zigmon-gw-helper.py): config.txt gets one tidy block (no line twice, a line set
    already outside it not repeated), switching off takes it out again, the rest of the file stays; a time zone must
    be a real tz name (no "..", no shell); an unknown verb or a wrong argument is refused;
  * the module is listed on the Pi and switches itself on when the HAT's DAC is there (a sndrpihifiberry card);
  * the display gets frames (240x240 RGB565, not one colour), the backlight is lit;
  * the buttons: B moves to the next page (the entity pirateaudio.button says the press and the page), on Now
    playing X sets the volume 5 % up, Y held 1.5 s stops the sounds, A + Y held identifies; the first press after the
    screen went dark only wakes it;
  * the settings: rotation and the Y pin check their values; install.sh installs the helper and its path unit.

    python3 test/review593_pizero_pirate.py < /dev/null

Port 20531 (the gateway). Every name and password is made up.
"""
import http.cookiejar
import importlib.util
import json
import os
import re
import ssl
import subprocess
import sys
import tempfile
import threading
import time
import urllib.request
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent
W = Path(tempfile.mkdtemp(prefix='zigmon-pirate-'))
GW = 20531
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


print('the root helper')
spec = importlib.util.spec_from_file_location('zgwhelper', HERE / 'esp32' / 'linux' / 'pi' / 'zigmon-gw-helper.py')
H = importlib.util.module_from_spec(spec)
spec.loader.exec_module(H)
base = '# my settings\ndtparam=audio=on\ndtparam=spi=on\ndtoverlay=vc4-kms-v3d\n[pi4]\narm_boost=1\n[all]\n'
on = H.config_pirate(base, True)
blk = on.split(H.BEGIN)[1]
# SPI0 with MISO (GPIO 9, the display's D/C) left free, no dtparam after an overlay line, no gpio-poweroff on the backlight
check(on.count(H.BEGIN) == 1 and 'dtoverlay=hifiberry-dac' in blk and 'gpio=25=op,dh' in blk and 'dtoverlay=spi0-2cs,no_miso' in blk and 'dtoverlay=pwm,pin=13,func=4' in blk
      and 'dtparam' not in blk and 'gpio-poweroff' not in on and on.startswith(base.rstrip('\n')) and blk.lstrip().startswith('[all]'),
      'switched on: %r' % on)
# (pre3) the block pre2 wrote (dtparam=spi=on: GPIO 9 held by the SPI driver) is replaced, the user's lines untouched
old_block = base + '\n' + H.BEGIN + '\n[all]\ndtparam=spi=on\ndtoverlay=hifiberry-dac\ngpio=25=op,dh\n' + H.END + '\n'
mig = H.config_pirate(old_block, True)
check(mig == on and mig.count('dtparam=spi=on') == 1 and mig.split(H.BEGIN)[0].rstrip('\n') == base.rstrip('\n'),
      'the old block migrated: %r' % mig)
check(H.config_pirate(on, True) == on, 'switched on twice: the same file')
off = H.config_pirate(on, False)
check(off == base and H.BEGIN not in off, 'switched off: the file as it was: %r' % off)
boot = W / 'boot'
boot.mkdir()
(boot / 'config.txt').write_text(base)
a = H.handle({'id': 'r1', 'verb': 'pirate-audio', 'args': {'on': True}}, boot=str(boot))
check(a['ok'] and a['reboot'] and 'hifiberry-dac' in (boot / 'config.txt').read_text(), 'pirate-audio on: %r' % a)
a = H.handle({'id': 'r2', 'verb': 'pirate-audio', 'args': {'on': True}}, boot=str(boot))
check(a['ok'] and not a['reboot'], 'pirate-audio on again: no reboot asked: %r' % a)
check(not H.handle({'verb': 'pirate-audio', 'args': {'on': 'yes'}}, boot=str(boot))['ok'], 'pirate-audio with a wrong argument')
root = W / 'root'
(root / 'usr/share/zoneinfo/Europe').mkdir(parents=True)
(root / 'usr/share/zoneinfo/Europe/Prague').write_text('x')
ran = []
a = H.handle({'verb': 'timezone', 'args': {'zone': 'Europe/Prague'}}, root=str(root), run=lambda v: ran.append(v) or 0)
check(a['ok'] and ran == [['timedatectl', 'set-timezone', 'Europe/Prague']], 'a time zone: %r %r' % (a, ran))
for z in ('../../etc/passwd', 'Europe/Prague; reboot', 'Mars/Olympus', ''):
    ran.clear()
    a = H.handle({'verb': 'timezone', 'args': {'zone': z}}, root=str(root), run=lambda v: ran.append(v) or 0)
    check(not a['ok'] and not ran, 'a bad time zone taken: %r' % z)
check(not H.handle({'verb': 'rm', 'args': {}})['ok'], 'an unknown verb')
(root / 'etc').mkdir()
(root / 'etc/hosts').write_text('127.0.0.1\tlocalhost\n::1\t\tlocalhost\n127.0.1.1\traspberrypi\n')
ran.clear()
a = H.handle({'verb': 'hostname', 'args': {'name': 'zigmon-pi'}}, root=str(root), run=lambda v: ran.append(v) or 0)
check(a['ok'] and ran == [['hostnamectl', 'set-hostname', 'zigmon-pi']] and '127.0.1.1\tzigmon-pi' in (root / 'etc/hosts').read_text()
      and 'raspberrypi' not in (root / 'etc/hosts').read_text() and '::1' in (root / 'etc/hosts').read_text(), 'a host name: %r' % a)
for nm in ('Zigmon', '-x', 'a b', 'a;reboot', ''):
    ran.clear()
    check(not H.handle({'verb': 'hostname', 'args': {'name': nm}}, root=str(root), run=lambda v: ran.append(v) or 0)['ok'] and not ran,
          'a bad host name taken: %r' % nm)
# the HAT's pins: never GPIO 20 with the DAC (I2S PCM_DIN, held by the kernel), whatever the Y setting
pihw = (HERE / 'esp32' / 'linux' / 'src' / 'pi_hw.cpp').read_text()
check('int nb = 4;' in pihw and 'if (yGpio == 20) btns[3] = 20;' in pihw and 'GPIO_V2_GET_LINEINFO_IOCTL' in pihw, 'the button lines')
inst = (HERE / 'esp32' / 'linux' / 'pi' / 'install.sh').read_text()
check('zigmon-gw-helper.py' in inst and 'zigmon-gw-helper.path' in inst and 'enable --now zigmon-gw-helper.path' in inst,
      'install.sh: the helper')

r = subprocess.run(['bash', str(HERE / 'esp32' / 'linux' / 'build.sh')], capture_output=True, text=True,
                   env=dict(os.environ, OUT=str(Path(os.environ.get('TMPDIR', '/tmp')) / 'zigmon-gw-linux-test')))
if not check(r.returncode == 0, 'build: ' + (r.stdout + r.stderr)[-1500:]):
    sys.exit(1)
BIN = r.stdout.strip().splitlines()[-1]
fake = W / 'hat'
fake.mkdir()
(fake / 'asound-cards').write_text(' 0 [sndrpihifiberry]: RPi-simple - snd_rpi_hifiberry_dac\n')
(fake / 'buttons').write_text('')
env = dict(os.environ, ZGW_DATA=str(W / 'gw'), ZGW_HTTPS_PORT=str(GW), ZGW_HTTP_PORT='0', ZGW_ACT_LED=str(W / 'noled'),
           ZGW_PI_FAKE=str(fake), ZGW_AUDIO_SINK=str(W / 'sink'))
(W / 'sink').mkdir()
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


def btn_state():
    return (web('/state')[1].get('entities') or {}).get('pirateaudio.button') or {}


def frame():
    try:
        return (fake / 'frame.rgb565').read_bytes()
    except OSError:
        return b''


try:
    check(until(lambda: 'ZIGMon Gateway CLI' in out(), 15), 'no start: ' + out()[-500:])
    code, s = web('/setup', {'password': 'admin pass 12'})
    CSRF[0] = s.get('csrf') or 'x'
    print('the module')
    code, ms = web('/modules')
    mods = {m.get('id'): m for m in (ms.get('modules') or [])}
    pm = mods.get('pirateaudio') or {}
    # (1.15.5) a clean flash: every module starts off, this one too (DAC there or not); switched on as a user does
    check(pm and pm.get('enabled') is False, 'a clean flash: off until switched on: %r' % pm)
    code, en = web('/m/pirateaudio/enabled', {'enabled': True})
    check(code == 200 and en.get('enabled') is True, 'switched on: %s %r' % (code, en))
    time.sleep(1.0)
    code, md = web('/m/pirateaudio')
    keys = [f.get('key') for f in ((md.get('schema') or {}).get('settings') or [])]
    check(code == 200 and {'rotation', 'y_pin', 'dark_after_s', 'off_in_silent'} <= set(keys), 'the settings on its page: %r' % keys)
    code, st = web('/m/pirateaudio/x/status')
    check(code == 200 and st.get('display') is True and st.get('detected') is True and st.get('reboot_needed') is False
          and any(p.get('gpio') == 20 and 'DAC' in p.get('role', '') for p in st.get('pins') or []), 'its status: %r' % st)
    f = until(lambda: (lambda b: b if len(b) == 240 * 240 * 2 else None)(frame()), 10)
    check(f and len(set(f[i:i + 2] for i in range(0, len(f), 2))) > 8, 'a frame drawn: %d bytes' % len(f or b''))
    check(until(lambda: (fake / 'backlight').read_text().strip().startswith('1'), 5), 'the backlight lit')

    print('the buttons')
    code, _ = web('/m/audio/enabled', {'enabled': True})
    check(code == 200, 'audio on: %s' % code)
    time.sleep(1.5)                                          # the pages are gathered once a second
    press('b 1', 'b 0')
    st = until(lambda: (lambda x: x if (x.get('attrs') or {}).get('presses') == 1 else None)(btn_state()), 5) or {}
    check(st.get('value') == 'b' and (st.get('attrs') or {}).get('page') == 'now playing', 'B: the next page: %r' % st)
    v0 = (web('/state')[1].get('entities') or {}).get('audio.volume', {}).get('value')
    press('x 1', 'x 0')
    v1 = until(lambda: (lambda v: v if v != v0 else None)((web('/state')[1].get('entities') or {}).get('audio.volume', {}).get('value')), 5)
    check(v1 is not None and v0 is not None and v1 == min(100, (v0 + 5) // 5 * 5), 'X on Now playing: louder %r -> %r' % (v0, v1))
    press('y 1', gap=1.8)
    press('y 0')
    st = until(lambda: (lambda x: x if x.get('value') == 'y_long' else None)(btn_state()), 5) or {}
    check(st.get('value') == 'y_long', 'Y held: stop: %r' % st)
    press('a 1', gap=0.05)
    press('y 1', gap=1.8)
    press('a 0', 'y 0')
    st = until(lambda: (lambda x: x if x.get('value') == 'a_y' else None)(btn_state()), 5) or {}
    check(st.get('value') == 'a_y' and re.search(r'identify.*Pirate Audio', out()), 'A + Y: identify: %r' % st)

    print('dark, then the first press wakes it')
    code, _ = web('/m/pirateaudio/settings', {'dark_after_s': 1})
    check(code == 200, 'dark after 1 s: %s' % code)
    check(until(lambda: (fake / 'backlight').read_text().strip() == '0', 16), 'the backlight went off (after the identify)')
    n = (btn_state().get('attrs') or {}).get('presses')
    press('b 1', 'b 0')
    check(until(lambda: (fake / 'backlight').read_text().strip().startswith('1'), 3), 'a press woke it')
    time.sleep(0.5)
    check((btn_state().get('attrs') or {}).get('presses') == n, 'the waking press did something')

    print('the settings')
    for bad_set in ({'rotation': '45'}, {'y_pin': '21'}, {'dark_after_s': 99999}):
        code, _ = web('/m/pirateaudio/settings', bad_set)
        check(code == 400, 'a bad setting taken: %r %s' % (bad_set, code))
    code, _ = web('/m/pirateaudio/settings', {'rotation': '180', 'y_pin': '20'})
    check(code == 200, 'rotation 180, Y on GPIO 20: %s' % code)
    # (pre4) the brightness and the dimmed level: the backlight file has the level
    code, _ = web('/m/pirateaudio/settings', {'brightness': 40, 'dim_level': 10, 'dark_after_s': 0})
    press('b 1', 'b 0')
    check(code == 200 and until(lambda: (fake / 'backlight').read_text().strip() == '1 40', 5), 'brightness 40 %%: %r' % (fake / 'backlight').read_text())
    code, _ = web('/m/pirateaudio/settings', {'dark_after_s': 1})
    check(until(lambda: (fake / 'backlight').read_text().strip() == '1 10', 6), 'dimmed to 10 %%: %r' % (fake / 'backlight').read_text())
    for bad_set in ({'brightness': 0}, {'dim_level': 60}):
        code, _ = web('/m/pirateaudio/settings', bad_set)
        check(code == 400, 'a bad brightness taken: %r' % bad_set)

    print('the screens')
    code, _ = web('/m/pirateaudio/settings', {'rotation': '270', 'screens': 'system,clock,network', 'dark_after_s': 0})
    check(code == 200, 'three screens: %s' % code)
    page = lambda: (web('/m/pirateaudio/x/status')[1] or {}).get('page')
    pg0 = page()
    press('b 1', 'b 0')
    pg1 = until(lambda: (lambda p: p if p != pg0 else None)(page()), 5)
    check(pg0 in ('system', 'clock', 'network') and pg1 in ('system', 'clock', 'network') and pg1 != pg0, 'next screen: %r -> %r %r' % (pg0, pg1, web('/m/pirateaudio/x/status')[1]))
    code, _ = web('/m/pirateaudio/settings', {'rotate_s': 5})
    pg2 = until(lambda: (lambda p: p if p != pg1 else None)(page()), 9)
    check(code == 200 and pg2, 'the next screen by itself after 5 s: %r' % pg2)
    for bad_set in ({'screens': 'home,tv'}, {'screens': 'home,home'}, {'screens': ''}, {'rotate_s': 3}, {'night_from': 24},
                    {'night_level': 90}, {'deck_style': 'pie'}):
        code, _ = web('/m/pirateaudio/settings', bad_set)
        check(code == 400, 'a bad screen setting taken: %r' % bad_set)
    code, v = web('/m/pirateaudio')
    sv = v.get('settings') or {}
    check(sv.get('screens') == 'system,clock,network' and sv.get('rotate_s') == 5 and sv.get('deck_style') == 'tiles', 'the settings read back: %r' % sv)

    print('ZIGMon\'s screens (PROTOCOL.md 26)')

    def colours(buf, rgb):   # how many pixels are close to an RGB565 colour
        r, g, b = rgb
        want = ((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3)
        n = 0
        for i in range(0, len(buf), 2):
            c = (buf[i] << 8) | buf[i + 1]
            if abs(((c >> 11) & 31) - (want >> 11)) <= 1 and abs(((c >> 5) & 63) - ((want >> 5) & 63)) <= 2 and abs((c & 31) - (want & 31)) <= 1:
                n += 1
        return n
    WARN, CRIT = (0xD2, 0x99, 0x22), (0xF8, 0x51, 0x49)
    web('/m/pirateaudio/settings', {'screens': 'zigmon,gateway', 'rotate_s': 0})
    lay = {'rev': 7, 'screens': [
        {'id': 'energy', 'name': 'Energy', 'refresh_s': 10, 'y': {'run': 'plug:kitchen', 'label': 'toggle'},
         'widgets': [{'id': 'pw', 'kind': 'big', 'at': [0, 0, 6, 3], 'label': 'Power', 'value': '1.84', 'unit': 'kW', 'color': 'warn'},
                     {'id': 'g', 'kind': 'gauge', 'at': [0, 3, 3, 3], 'num': 40, 'value': '40', 'unit': '%'},
                     {'id': 'sp', 'kind': 'spark', 'at': [3, 3, 3, 3], 'values': [1, 3, 2, 5]}]},
        {'id': 'alarm', 'name': 'Alarm', 'when': {'widget': 'door', 'alert': True},
         'widgets': [{'id': 'door', 'kind': 'list', 'at': [0, 0, 6, 6], 'items': [{'label': 'Front door', 'value': 'closed', 'color': 'ok'}]}]},
        {'id': 'night', 'name': 'Night', 'when': {'from': '00:00', 'to': '00:00'},
         'widgets': [{'id': 'q', 'kind': 'qr', 'at': [0, 0, 6, 6], 'modules': 21, 'bits': 'f' * 112}]}]}
    code, r = web('/m/pirateaudio/x/screens', lay)
    check(code == 200 and r.get('rev') == 7, 'the screens taken: %s %r' % (code, r))
    code, st = web('/m/pirateaudio/x/screens_status')
    check(st.get('screens') == 3 and st.get('showing') == 2, 'three screens, two showing (the alarm hidden until its door alerts): %r' % st)
    check(until(lambda: page() == 'zigmon', 5), 'the first page is ZIGMon\'s: %r' % page())
    f1 = until(lambda: (lambda b: b if colours(b, WARN) > 400 else None)(frame()), 5)
    check(f1, 'the big value drawn in warn')
    code, r = web('/m/pirateaudio/x/values', {'widgets': [{'id': 'pw', 'value': '3.20', 'color': 'crit'}]})
    check(code == 200 and r.get('updated') == 1, 'a value: %s %r' % (code, r))
    check(until(lambda: colours(frame(), CRIT) > 400, 5), 'the new value drawn in crit')
    web('/m/pirateaudio/x/values', {'widgets': [{'id': 'door', 'items': [{'label': 'Front door', 'value': 'open', 'color': 'crit'}]}]})
    check(until(lambda: web('/m/pirateaudio/x/screens_status')[1].get('showing') == 3, 5), 'the alarm shows once its door alerts')
    # Y on the Energy screen runs its item: a gateway event for ZIGMon
    p0 = web('/m/pirateaudio/x/screens_status')[1].get('presses', 0)
    press('y 1', 'y 0')
    check(until(lambda: web('/m/pirateaudio/x/screens_status')[1].get('presses', 0) == p0 + 1, 5),
          'Y ran the screen\'s item: %r' % web('/m/pirateaudio/x/screens_status')[1])
    for bad_lay in ({'rev': 1, 'screens': [{'id': 'a', 'widgets': [{'id': 'w', 'kind': 'pie', 'at': [0, 0, 1, 1]}]}]},
                    {'rev': 1, 'screens': [{'id': 'a', 'widgets': [{'id': 'w', 'kind': 'big', 'at': [4, 0, 3, 1]}]}]},
                    {'rev': 1, 'screens': [{'id': 'a'}, {'id': 'a'}]},
                    {'rev': 1, 'screens': [{'id': 'a', 'when': {'from': '25:00', 'to': '01:00'}}]},
                    {'rev': 1, 'screens': [{'id': 'a', 'widgets': [{'id': 'q', 'kind': 'qr', 'at': [0, 0, 2, 2], 'modules': 22, 'bits': '00'}]}]},
                    {'rev': 1, 'screens': [{'id': 'a', 'x': {'run': 'a b'}}]},
                    {'screens': []}):
        code, r = web('/m/pirateaudio/x/screens', bad_lay)
        check(code == 400 and r.get('error'), 'a bad layout taken: %r -> %s %r' % (bad_lay, code, r))
    check(web('/m/pirateaudio/x/screens_status')[1].get('rev') == 7, 'a bad layout changed nothing')
finally:
    proc.terminate()
    try:
        proc.wait(5)
    except Exception:                                       # noqa: BLE001
        proc.kill()

if bad:
    print(out()[-1500:])
    print('%d check(s) FAILED' % len(bad))
    sys.exit(1)
print('review593_pizero_pirate: all good')
