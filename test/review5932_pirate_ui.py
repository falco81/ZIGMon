#!/usr/bin/env python3
"""(1.15.1) The Pirate Audio module page drawn as controls of its own, and its brightness that works:

  * the backlight's brightness without the hardware PWM (no dtoverlay=pwm yet, or no reboot since): software PWM on
    the GPIO line, so the level is set (pi_hw.cpp), not only on and off; the status says how (backlight_mode) and why
    not the hardware PWM (pwm_problem); the PWM chip found by its device, not taken to be pwmchip0;
  * POST /api/m/pirateaudio/x/preview: a brightness, a level or a rotation tried at once, not saved, back to the saved
    settings after a while (ZGW_PIRATE_PREVIEW_MS here); saving the settings applies them at once and ends the preview;
  * the page (test/review5932_pirate_ui.js): sliders that send the preview while dragged and save on release, the four
    orientations as pictures of the HAT, the eight screens as thumbnails - shown or hidden by a click, reordered by the
    arrows and by dragging - the night as 24 hours with two handles; every change saved; a desktop and a phone.

    python3 test/review5932_pirate_ui.py < /dev/null

Port 20533 (the gateway). Every name and password is made up. Screenshots: $SHOTS (or a temporary folder).
"""
import http.cookiejar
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
W = Path(tempfile.mkdtemp(prefix='zigmon-pirate-ui-'))
GW = 20533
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


print('the sources')
pihw = (HERE / 'esp32' / 'linux' / 'src' / 'pi_hw.cpp').read_text()
check('softStart()' in pihw and 'clock_nanosleep' in pihw and 'g_duty' in pihw, 'software PWM on the backlight line')
check('findPwmChip' in pihw and '20c000' in pihw, 'the PWM chip found by its device')
check('const char* kPwm = "/sys/class/pwm/pwmchip0"' not in pihw, 'pwmchip0 no longer assumed')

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
           ZGW_PI_FAKE=str(fake), ZGW_AUDIO_SINK=str(W / 'sink'), ZGW_PIRATE_PREVIEW_MS='2500')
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




def bl():
    try:
        return (fake / 'backlight').read_text().strip()
    except OSError:
        return ''


try:
    check(until(lambda: 'ZIGMon Gateway CLI' in out(), 15), 'no start: ' + out()[-500:])
    code, s = web('/setup', {'password': 'admin pass 12'})
    CSRF[0] = s.get('csrf') or 'x'
    # (5.94) a clean flash starts with every module off: the HAT's switched on first
    code, _ = web('/m/pirateaudio/enabled', {'enabled': True})
    check(code == 200, 'the Pirate Audio module on: %s' % code)
    print('the brightness')
    web('/m/pirateaudio/settings', {'brightness': 60, 'dark_after_s': 0, 'night_from': 0, 'night_to': 0, 'off_in_silent': False})
    check(until(lambda: bl() == '1 60', 5), 'saved 60 %% applied: %r' % bl())
    code, st = web('/m/pirateaudio/x/status')
    check(code == 200 and st.get('backlight_mode') == 'soft' and st.get('pwm') is True and 'pwm_problem' in st and 'preview' in st,
          'the status: software PWM without the hardware one: %r' % {k: st.get(k) for k in ('backlight_mode', 'pwm', 'pwm_problem', 'preview')})
    (fake / 'pwm').write_text('')
    check(web('/m/pirateaudio/x/status')[1].get('backlight_mode') == 'pwm', 'the status: hardware PWM')
    (fake / 'pwm').unlink()
    print('the preview')
    code, r = web('/m/pirateaudio/x/preview', {'brightness': 23})
    check(code == 200, 'preview taken: %s %r' % (code, r))
    check(until(lambda: bl() == '1 23', 2), 'the preview at once: %r' % bl())
    check(web('/m/pirateaudio')[1].get('settings', {}).get('brightness') == 60, 'the preview not saved')
    check(web('/m/pirateaudio/x/status')[1].get('preview') is True, 'the status says a preview runs')
    code, r = web('/m/pirateaudio/x/preview', {'level': 0})
    check(until(lambda: bl() == '0', 2), 'a level of 0: dark: %r' % bl())
    check(until(lambda: bl() == '1 60', 6), 'back to the saved level after the preview: %r' % bl())
    web('/m/pirateaudio/x/preview', {'brightness': 35})
    check(until(lambda: bl() == '1 35', 2), 'preview again: %r' % bl())
    web('/m/pirateaudio/settings', {'brightness': 35})
    time.sleep(3.5)
    check(bl() == '1 35', 'saved: kept after the preview time: %r' % bl())
    web('/m/pirateaudio/x/preview', {'rotation': 90})
    check(until(lambda: web('/m/pirateaudio/x/status')[1].get('preview') is True, 2), 'a rotation previewed')
    web('/m/pirateaudio/x/preview', {'end': True})
    check(web('/m/pirateaudio/x/status')[1].get('preview') is False, 'end: the preview over')
    for badp in ({'brightness': 101}, {'rotation': 45}, {'level': 'x'}, {}):
        code, r = web('/m/pirateaudio/x/preview', badp)
        check(code == 400 and r.get('error'), 'a bad preview refused: %r -> %s %r' % (badp, code, r))
    print('a reboot due while the HAT runs (1.15.3)')
    (fake / 'reboot-pending').write_text('')
    code, st = web('/m/pirateaudio/x/status')
    check(st.get('reboot_needed') is True and st.get('reboot_apply') is True,
          'the HAT runs and new lines wait: reboot_apply: %r' % {k: st.get(k) for k in ('reboot_needed', 'reboot_apply', 'display')})
    ov = next((m.get('overview') or {} for m in web('/modules')[1].get('modules', []) if m.get('id') == 'pirateaudio'), {})
    check('switch the HAT on' not in (ov.get('text') or '') and ov.get('level') == 'ok',
          'the overview does not say the running HAT needs switching on: %r' % ov)
    print('the page')
    web('/m/pirateaudio/settings', {'brightness': 60, 'screens': 'home,now,deck,zigmon,clock,network,system,gateway', 'rotation': '270',
                                    'dark_after_s': 120, 'night_from': 22, 'night_to': 7})
    got = subprocess.run(['node', str(HERE / 'test' / 'review5932_pirate_ui.js')], capture_output=True, text=True, timeout=600,
                         env=dict(os.environ, H_CFG=json.dumps({'base': 'https://127.0.0.1:%d' % GW, 'password': 'admin pass 12', 'shots': SHOTS})))
    try:
        res = json.loads(got.stdout.strip().splitlines()[-1])
    except Exception:                                       # noqa: BLE001
        res = {'bad': ['the page test: ' + (got.stdout + got.stderr)[-1500:]], 'checked': 0}
    for x in res.get('bad', []):
        check(False, x)
    print('  page checks: %d' % res.get('checked', 0))
    sv = web('/m/pirateaudio')[1].get('settings') or {}
    check(sv.get('rotation') == '90', 'the rotation the page chose, saved: %r' % sv.get('rotation'))
    check(sv.get('screens', '').split(',')[:2] == ['now', 'home'] and 'clock' not in sv.get('screens', ''),
          'the screens the page reordered and hid, saved: %r' % sv.get('screens'))
    check(isinstance(sv.get('brightness'), int) and sv.get('brightness') != 60, 'the brightness the slider set, saved: %r' % sv.get('brightness'))
    check(sv.get('night_from') != 22, 'the night moved on the page, saved: %r' % sv.get('night_from'))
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
print('review5932_pirate_ui: all good')
