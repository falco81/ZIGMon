#!/usr/bin/env python3
"""(5.63) The Zigbee channel advisor: which Zigbee channel suits the house, from the noise each ESP32 gateway's EFR32
measures on the 16 Zigbee channels (its spectrum, esp32/PROTOCOL.md 14.5 - the efr32radio.noise_11..26 sensors ZIGMon
already receives) and the user's UniFi access points' 2.4 GHz Wi-Fi (channel, width, utilisation). It only advises.

  * the arithmetic: Zigbee channel k at 2405 + 5 (k - 11) MHz, Wi-Fi n at 2407 + 5 n; a 20 MHz channel covers +-9 MHz
    fully, its edge and skirt less; 40 MHz bonded above (1-4), below (10-13) or either side (5-9);
  * the ranking: quieter and clear of the access points first; 15 / 20 / 25 / 11 preferred on a tie; 26 marked (lower
    TX power on some devices) and held back; reasons in words ("3 dB quieter than channel 11", "overlaps Hall AP on
    Wi-Fi 1"); keep / change / unknown (the channel not known: the page asks) / nodata;
  * never a change: "auto_change" false, nothing published to the broker, the bridge's channel untouched;
  * the daemon: off by default (enabled false), an administrator's (an operator and a viewer get 403), the current
    channel from Zigbee2MQTT's bridge/info or else the page's pick, gateways from their efr32radio noise, access points
    from the UniFi detail (offline ones and 5 GHz radios left out); worked out on request only, kept while the same;
  * the page (Playwright, desktop and phone): Settings > Devices > Zigbee, the card off, then on: the verdict, the
    picture (your Wi-Fi above, the 16 channels below), the ranking, the caution; "I don't know" picker when the channel
    is not known; nothing wider than the window; screenshots into SHOTS.

    python3 test/review5633_zigbee_channel.py < /dev/null

Ports 21890 (the API), 21891 (the fake gateway), 21892 (php -S). Every name and number is made up.
"""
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
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(HERE / 'test'))
W = Path(tempfile.mkdtemp(prefix='zigmon-zbch-'))
API_PORT, GW_PORT, PHP_PORT = 21890, 21891, 21892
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

print('the arithmetic')
check(zigmon.zigbee_mhz(11) == 2405 and zigmon.zigbee_mhz(26) == 2480 and zigmon.zigbee_mhz(15) == 2425, 'Zigbee centres')
check(zigmon.wifi24_mhz(1) == 2412 and zigmon.wifi24_mhz(6) == 2437 and zigmon.wifi24_mhz(13) == 2472 and zigmon.wifi24_mhz(14) == 2484,
      'Wi-Fi centres')
ov = zigmon.zigbee_overlap
# Wi-Fi 1 (2402-2422): Zigbee 11-14 inside; 15 (2425) only its skirt; Wi-Fi 6: 16-19 inside; Wi-Fi 11: 21-24 inside
check([k for k in range(11, 27) if ov(k, 1, 20) >= 1] == [11, 12, 13, 14], 'Wi-Fi 1 covers 11-14: %r' % [ov(k, 1, 20) for k in range(11, 27)])
check([k for k in range(11, 27) if ov(k, 6, 20) >= 1] == [16, 17, 18, 19], 'Wi-Fi 6 covers 16-19')
check([k for k in range(11, 27) if ov(k, 11, 20) >= 1] == [21, 22, 23, 24], 'Wi-Fi 11 covers 21-24')
check(all(0 < ov(k, c, 20) < 0.4 for k, c in ((15, 1), (15, 6), (20, 6), (20, 11), (25, 11))), 'the gaps 15 / 20 / 25: only skirts')
check(ov(26, 11, 20) == 0.1 and ov(26, 13, 20) == 1.0 and ov(11, 11, 20) == 0, 'channel 26 under Wi-Fi 13; far from Wi-Fi 1 nothing')
check(ov(13, 3, 20) == 1.0 and ov(17, 3, 20) == 0.1 and ov(19, 1, 40) == 0.1, 'the skirt: %r' % [ov(17, 3, 20), ov(19, 1, 40)])
# 40 MHz: above the primary on 1-4, below on 10-13, either side on 5-9
check(ov(18, 1, 40) == 1.0 and ov(18, 1, 20) == 0, '40 MHz on Wi-Fi 1 reaches 18')
check(ov(17, 11, 40) == 1.0 and ov(16, 11, 40) < 1.0 and ov(26, 11, 40) < 1.0, '40 MHz on Wi-Fi 11 goes down to 17')
check(ov(13, 6, 40) == 1.0 and ov(22, 6, 40) == 1.0, '40 MHz on Wi-Fi 6: both sides (the controller does not say which)')
check(zigmon.wifi24_blocks(6, None) == [(2437, 10)] and zigmon.wifi24_blocks(1, 40) == [(2422, 20)], 'blocks')

print('the ranking')
NOISE = [-95, -94, -93, -92, -96, -70, -72, -71, -75, -97, -80, -82, -81, -79, -98, -99]   # 11..26
APS = [{'name': 'Hall AP', 'channel': 1, 'width': 20, 'utilization': 30}, {'name': 'Attic AP', 'channel': 6, 'width': 40},
       {'name': 'Hall AP', 'channel': 11, 'width': 20, 'utilization': 12}]
a = zigmon.zigbee_channel_advice([{'name': 'Hall gateway', 'noise': NOISE}], APS, 11, 'zigbee2mqtt')
check(a['auto_change'] is False and a['current'] == 11 and a['current_from'] == 'zigbee2mqtt', 'never a change, the channel: %r' % a['current'])
check(a['ranked'][0] == 25 and a['verdict'] == 'change', 'the best and the verdict: %r %r' % (a['ranked'][:4], a['verdict']))
check(a['summary'].startswith('Channel 25 would be clearly better than 11: 3 dB quieter than channel 11, away from your access points '
                              'on Wi-Fi 1, 6, 11 - channel 11 overlaps Hall AP on Wi-Fi 1.'), 'the summary: ' + a['summary'])
check(a['best'][0]['reasons'] == ['3 dB quieter than channel 11', 'away from your access points on Wi-Fi 1, 6, 11'], 'the reasons: %r' % a['best'])
r26 = next(r for r in a['channels'] if r['channel'] == 26)
check(r26['low_power'] and 'some devices transmit less (or not at all) on 26' in r26['reasons'] and a['ranked'].index(26) > a['ranked'].index(25),
      '26: the quietest, but marked and behind 25: %r' % a['ranked'][:4])
r11 = next(r for r in a['channels'] if r['channel'] == 11)
check(any('overlaps Hall AP on Wi-Fi 1' in x for x in r11['reasons']) and r11['wifi'][0]['how'] == 'inside', 'channel 11 under Wi-Fi 1: %r' % r11['reasons'])
check(len(a['channels']) == 16 and [r['mhz'] for r in a['channels']][::5] == [2405, 2430, 2455, 2480], 'every channel with its MHz')
# the channel in use is good: keep it; one only a little better: keep it too
k = zigmon.zigbee_channel_advice([{'name': 'g', 'noise': NOISE}], APS, 25)
check(k['verdict'] == 'keep' and k['summary'] == 'Channel 25 is the best here. Keep it.', 'keep the best: %r' % k['summary'])
k = zigmon.zigbee_channel_advice([{'name': 'g', 'noise': NOISE}], APS, 26)
check(k['verdict'] == 'keep' and 'only a little better' in k['summary'], 'keep a near one: %r %r' % (k['verdict'], k['summary']))
# unknown: the page asks
u = zigmon.zigbee_channel_advice([{'name': 'g', 'noise': NOISE}], APS, None)
check(u['verdict'] == 'unknown' and u['current'] is None and 'Which channel does your Zigbee network use?' in u['summary'], 'unknown: %r' % u['summary'])
check(zigmon.zigbee_channel_advice([], APS, 99)['current'] is None, 'a channel out of range is unknown')
# the Wi-Fi alone (no EFR32): the gaps win, 15 / 20 / 25 ahead of 26
APS20 = [dict(x, width=20) for x in APS]
w = zigmon.zigbee_channel_advice([], APS20, None)
check(not w['measured'] and w['ranked'][:3] == [15, 25, 20] or w['ranked'][:3] == [25, 15, 20] or set(w['ranked'][:3]) == {15, 20, 25},
      'Wi-Fi only: the gaps first: %r' % w['ranked'][:5])
check(set(w['ranked'][:3]) == {15, 20, 25} and w['ranked'].index(26) >= 3, 'Wi-Fi only, 26 not before the gaps: %r' % w['ranked'][:5])
# the noise alone (no UniFi): the quietest wins, the preference breaks a tie
n = zigmon.zigbee_channel_advice([{'name': 'g', 'noise': [-90] * 16}], [], None)
check(n['ranked'][:4] == [15, 20, 25, 11], 'a tie: 15, 20, 25, 11: %r' % n['ranked'][:5])
# two gateways: the mean of the power (dBm through mW); a value that is not a number left out
two = zigmon.zigbee_channel_advice([{'name': 'a', 'noise': [-90] * 16}, {'name': 'b', 'noise': [-80] + [None, True, 'x'] + [-90] * 12}], [], None)
r = {x['channel']: x for x in two['channels']}
check(r[11]['noise'] == -82.6 and r[11]['noise_worst'] == -80 and r[12]['noise'] == -90, 'two gateways: %r %r' % (r[11]['noise'], r[12]['noise']))
check(two['gateways'] == ['a', 'b'], 'the gateways named')
# nothing at all
z = zigmon.zigbee_channel_advice([{'name': 'off', 'noise': [None] * 16}], [{'channel': 'x'}, {'channel': 40}], 11)
check(z['verdict'] == 'nodata' and z['ranked'] == [] and z['best'] == [], 'no data: %r' % z['verdict'])
# 40 MHz on Wi-Fi 6 (both sides) pushes 15 and 20 down
f = zigmon.zigbee_channel_advice([], [{'name': 'Wide', 'channel': 6, 'width': 40}], None)
check(f['ranked'][0] not in (15, 20) and next(x for x in f['channels'] if x['channel'] == 15)['wifi'][0]['overlap'] == 1.0,
      '40 MHz on 6 covers 15 and 20: %r' % f['ranked'][:4])

print('the daemon')
for p in (API_PORT, GW_PORT, PHP_PORT):
    s = socket.socket()
    s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    try:
        s.bind(('127.0.0.1', p))
    except OSError:
        print('port %d busy' % p)
        sys.exit(2)
    finally:
        s.close()
import mockesp_efr32                                        # noqa: E402
LOG = []
zigmon.log = lambda msg, level='info', *a, **k: LOG.append('%s %s' % (level, msg))
zigmon.load_config()
(W / 'state').mkdir()
zigmon.CONFIG.update({
    'db_file': str(W / 'z.db'), 'api_port': API_PORT, 'api_host': '127.0.0.1', 'token_file': str(W / 'token'),
    'pin': '', 'sensors': [], 'plugs': [], 'mqtt_host': '', 'log_file': '', 'state_dir': str(W / 'state'),
    'debug': 0, 'blacklist': 0, 'public_view': False, 'deck_dir': str(W / 'nodeck'), 'heating_enforce': 'never', 'webproxy': 0})
check(zigmon.DEFAULTS.get('zigbee_channel_advisor') is False, 'off by default')
d = zigmon.Daemon()
d.notify = lambda *a, **k: None
d.ESP_WAIT_S = 1
d.ESP_BACKOFF_S = (0.2, 0.5)
d.ESP_HELLO_S = 2
published = []
d.say = lambda *a, **k: published.append(a)   # everything published goes through say()
GID = 'c0ffee00a001'
gw = mockesp_efr32.Efr32Gateway(GW_PORT, name='Hall gateway', gw_id=GID).start()
gw.efr_noise = list(NOISE)
api = zigmon.ApiServer(d)
api.start()
time.sleep(0.3)


def call(path, body=None, session=None):
    headers = {'X-Zigmon-Token': d.token, 'Content-Type': 'application/json', 'X-Zigmon-Client': '192.168.40.10'}
    if session:
        headers['X-Zigmon-Session'] = session
    req = urllib.request.Request('http://127.0.0.1:%d%s' % (API_PORT, path), headers=headers,
                                 data=None if body is None else json.dumps(body).encode(), method='GET' if body is None else 'POST')
    try:
        with urllib.request.urlopen(req, timeout=60) as r:
            return r.status, json.loads(r.read() or b'{}')
    except urllib.error.HTTPError as e:
        try:
            return e.code, json.loads(e.read() or b'{}')
        except ValueError:
            return e.code, {}


try:
    d.account_add('owner', 'admin', 'owner pass 12', must_change=False, quiet=True)
    d.account_add('olga', 'operator', 'olga pass 1234', must_change=False, quiet=True)
    d.account_add('eva', 'viewer', 'eva pass 1234', must_change=False, quiet=True)
    S = call('/api/auth/login', {'name': 'owner', 'password': 'owner pass 12'})[1].get('token') or ''
    SO = call('/api/auth/login', {'name': 'olga', 'password': 'olga pass 1234'})[1].get('token') or ''
    SV = call('/api/auth/login', {'name': 'eva', 'password': 'eva pass 1234'})[1].get('token') or ''
    code, out = call('/api/esp', {'action': 'pair', 'address': '127.0.0.1:%d' % GW_PORT, 'code': gw.new_code(), 'fingerprint': gw.fingerprint,
                                  'confirmed': True, 'name': 'Hall gateway'}, S)
    check(code == 200, 'pairing: %s %r' % (code, out))
    until(lambda: next((g for g in d.esp_admin_view()['gateways'] if g['id'] == GID), {}).get('online'), 10)
    call('/api/esp', {'action': 'detect', 'id': GID}, S)
    code, out = call('/api/esp', {'action': 'module', 'id': GID, 'module': 'efr32radio', 'on': True}, S)
    check(code == 200 and gw.efr_on, 'efr32radio on: %s %r' % (code, out))
    check(until(lambda: (next((g for g in d.esp_admin_view()['gateways'] if g['id'] == GID), {}).get('radio2') or {}).get('noise'), 15),
          'the gateway\'s EFR32 noise did not arrive')
    code, out = call('/api/zigbee/channel-advice', session=S)
    check(code == 200 and out.get('enabled') is False and 'channels' not in out, 'off: %s %r' % (code, out))
    check(call('/api/zigbee/channel-advice', session=SO)[0] == 403 and call('/api/zigbee/channel-advice', session=SV)[0] == 403
          and call('/api/zigbee/channel-advice')[0] in (401, 403), 'an operator, a viewer and nobody: 403')
    code, out = call('/api/config', {'zigbee_channel_advisor': 1, 'pin': '', 'session': S}, S)
    check(code == 200 and zigmon.CONFIG.get('zigbee_channel_advisor') in (1, True), 'switched on: %s %r' % (code, out))
    # the UniFi detail: two access points, a 5 GHz radio and an offline one left out
    d.wifi['detail'] = {'checked': time.time(), 'aps': [
        {'name': 'Hall AP', 'mac': '02:00:5e:10:20:30', 'state': 'online',
         'radios': [{'band': '2.4', 'channel': 1, 'width': 20, 'utilization': 30}, {'band': '5', 'channel': 36, 'width': 80}]},
        {'name': 'Attic AP', 'mac': '02:00:5e:10:55:60', 'state': 'online', 'radios': [{'band': '2.4', 'channel': 6, 'width': 40}]},
        {'name': 'Hall AP', 'mac': '02:00:5e:10:20:31', 'state': 'online', 'radios': [{'band': '2.4', 'channel': 11, 'width': 20, 'utilization': 12}]},
        {'name': 'Shed AP', 'mac': '02:00:5e:10:99:99', 'state': 'offline', 'radios': [{'band': '2.4', 'channel': 3, 'width': 20}]}]}
    d.bridge['channel'] = None
    code, out = call('/api/zigbee/channel-advice', session=S)
    check(code == 200 and out.get('enabled') and out['verdict'] == 'unknown' and out['current'] is None, 'unknown channel: %r' % out.get('verdict'))
    check([x['name'] for x in out['aps']] == ['Hall AP', 'Attic AP', 'Hall AP'] and out['gateways'] == ['Hall gateway'] and out['measured'],
          'the sources: %r %r' % (out.get('aps'), out.get('gateways')))
    check(out['ranked'][0] == 25 and out['auto_change'] is False, 'the best: %r' % out['ranked'][:3])
    code, out = call('/api/zigbee/channel-advice?current=11', session=S)
    check(out['current'] == 11 and out['current_from'] == 'you' and out['verdict'] == 'change', 'the page\'s pick: %r' % out.get('current_from'))
    check(call('/api/zigbee/channel-advice?current=../1', session=S)[1]['current'] is None, 'a pick that is not a channel')
    d.bridge['channel'] = 25
    code, out = call('/api/zigbee/channel-advice?current=11', session=S)
    check(out['current'] == 25 and out['current_from'] == 'zigbee2mqtt' and out['verdict'] == 'keep', 'Zigbee2MQTT\'s channel wins: %r' % out.get('current'))
    # kept while the same, worked out again when something changes
    first = d.zigbee_channel_view()
    check(d.zigbee_channel_view() is first, 'kept while the same')
    d.bridge['channel'] = 15
    check(d.zigbee_channel_view() is not first, 'worked out again on a change')
    check(not published and d.bridge['channel'] == 15, 'nothing published, the channel untouched: %r' % published)
    d.bridge['channel'] = 11

    # ---- the page -----------------------------------------------------------------------------------------------------
    node_path = subprocess.run(['npm', 'root', '-g'], capture_output=True, text=True).stdout.strip()
    if os.environ.get('NO_PAGE') or not node_path or not (Path(node_path) / 'playwright').exists():
        print('(the page left out: NO_PAGE or no playwright)')
    else:
        print('the page')
        js = (HERE / 'web' / 'index.php').read_text()
        r = subprocess.run(['node', '-e', '''
const src = require("fs").readFileSync(process.argv[1], "utf8");
const a = src.indexOf("/* (5.63) the Zigbee channel advisor - asked"), b = src.indexOf("/* (5.63) end of the Zigbee channel advisor */");
if (a < 0 || b < 0) { console.log("no block"); process.exit(1); }
new Function(src.slice(a, b)); console.log("ok");''', str(HERE / 'web' / 'index.php')], capture_output=True, text=True)
        check(r.returncode == 0 and 'ok' in r.stdout, 'the advisor block does not parse: %s %s' % (r.stdout, r.stderr[-300:]))
        check("zigmon_relay('/api/zigbee/channel-advice'" in js, 'the relay')
        web = W / 'web'
        shutil.copytree(str(HERE / 'web'), str(web))
        tx = (web / 'zigmon-api.php').read_text()
        tx = tx.replace("const ZIGMON_PORT  = 9849;", "const ZIGMON_PORT  = %d;" % API_PORT)
        tx = tx.replace("const ZIGMON_TOKEN = '/run/zigmon/api-token';", "const ZIGMON_TOKEN = '%s';" % (W / 'token'))
        (web / 'zigmon-api.php').write_text(tx)
        (W / 'token').write_text(d.token)
        call('/api/config', {'zigbee_channel_advisor': 0, 'pin': '', 'session': S}, S)
        php = subprocess.Popen(['php', '-S', '127.0.0.1:%d' % PHP_PORT, '-t', str(web)], cwd=str(web), stdout=subprocess.DEVNULL,
                               stderr=subprocess.DEVNULL, stdin=subprocess.DEVNULL, env=dict(os.environ, PHP_CLI_SERVER_WORKERS='6'))
        try:
            until(lambda: socket.create_connection(('127.0.0.1', PHP_PORT), 0.2).close() or True, 10)
            shots = os.environ.get('SHOTS') or str(W / 'shots')
            ctl = W / 'ctl'

            def control():
                # the page script asks for a state by writing ctl; this answers it
                while php.poll() is None:
                    if ctl.exists():
                        want = ctl.read_text().strip()
                        ctl.unlink()
                        if want == 'on':
                            zigmon.CONFIG['zigbee_channel_advisor'] = True
                        elif want == 'off':
                            zigmon.CONFIG['zigbee_channel_advisor'] = False
                        elif want == 'unknown':
                            d.bridge['channel'] = None
                        elif want == 'keep':
                            d.bridge['channel'] = 25
                        elif want == 'change':
                            d.bridge['channel'] = 11
                        elif want == 'nodata':
                            d._esp_radio2 = lambda r, rt: None
                            d.wifi['detail'] = {}
                            d._zb_advice = None
                        (W / 'ack').write_text(want)
                    time.sleep(0.05)
            import threading
            threading.Thread(target=control, daemon=True).start()
            got = subprocess.run(['node', str(HERE / 'test' / 'review5633_zigbee_channel_ui.js')], capture_output=True, text=True, timeout=600,
                                 cwd=str(W), stdin=subprocess.DEVNULL,
                                 env=dict(os.environ, NODE_PATH=node_path, H_CFG=json.dumps({'base': 'http://127.0.0.1:%d' % PHP_PORT, 'shots': shots,
                                                                                               'ctl': str(ctl), 'ack': str(W / 'ack')})))
            try:
                res = json.loads((got.stdout.strip().splitlines() or ['{}'])[-1])
            except ValueError:
                res = {'bad': ['the page script: ' + (got.stdout + got.stderr)[-1500:]]}
            for b_ in res.get('bad') or []:
                check(False, 'page: ' + b_)
            for line in res.get('said') or []:
                print('  ' + line)
            check(res.get('checked', 0) >= 20, 'the page checked too little: %r' % res.get('checked'))
            print('  %d page checks' % res.get('checked', 0))
        finally:
            php.terminate()
finally:
    try:
        gw.stop()
    except Exception:                                       # noqa: BLE001
        pass
    try:
        api.stop()
    except Exception:                                       # noqa: BLE001
        pass

if bad:
    print('\n%d FAILED' % len(bad))
    sys.exit(1)
print('\nall good')
shutil.rmtree(str(W), ignore_errors=True)
