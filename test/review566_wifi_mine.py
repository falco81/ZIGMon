"""5.66: the Wi-Fi sniffers' alerts matched against the house's own Wi-Fi (the UniFi controller).

    python3 test/review566_wifi_mine.py

  * the AP MAC family is the firmware's (core_wifiown familyMatch), case by case;
  * an alert whose target is one of your devices, or whose address is one of your access points under attack, says
    whose ("against your device ..."), is high and a standing alert, and goes to the desktop app as its own kind
    ("mine", a title of its own) - with no address in it;
  * a flood of probes sent in the name of your device is said ("sent as your device"), not raised;
  * an alert about strangers is as it was;
  * two of your devices attacked from one access point are two alerts;
  * the WiFi tab's state carries the sniffers, the alerts with whose they were, and the addresses hit; the app's
    Network security topic the attacks on yours, names only;
  * the page: the WiFi tab's Security part draws the verdict, the sniffers and the alerts (yours marked, a filter
    for yours only), the access point tile and the device row are marked - no error, at a desk and on a phone.

Each fails on 5.65.1. Every name and address here is made up. Ports 19566 (the daemon), 19567 (php -S).
"""
import json
import os
import re
import shutil
import socket
import subprocess
import sys
import tempfile
import time
import urllib.request
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent
W = Path(tempfile.mkdtemp(prefix='zigmon-review566-'))
API_PORT, PHP_PORT = 19566, 19567
bad = []
PROCS = []


def check(ok, what):
    if not ok:
        bad.append(what)
        print('  FAILED: ' + what)
    return ok


sys.argv = ['zigmon']
sys.path.insert(0, str(HERE))
import zigmon                                                # noqa: E402

zigmon.log = lambda *a, **k: None
zigmon.load_config()
(W / 'state').mkdir()
zigmon.CONFIG.update({'db_file': str(W / 'z.db'), 'api_port': API_PORT, 'api_host': '127.0.0.1',
                      'token_file': str(W / 'token'), 'pin': '', 'plugs': [], 'sensors': [], 'mqtt_host': '',
                      'log_file': '', 'state_dir': str(W / 'state')})

ADDRESS = re.compile(r'([0-9a-f]{2}[:-]){5}[0-9a-f]{2}', re.I)
AP_MAC = '74:AC:B9:10:20:30'          # made up: the access point "Hall AP"
AP_BSSID = '76:AC:B9:10:20:31'        # its family: locally administered first octet, same high nibble of the last
AP2_MAC = '74:AC:B9:40:50:60'
PHONE = '3c:22:fb:01:02:03'           # made up: "Jana's phone" on HomeNet
LAPTOP = '3c:22:fb:0a:0b:0c'
STRANGER = '12:34:56:78:9a:bc'

print('the AP MAC family, as the firmware has it')
f = zigmon.wifi_family_match
m = zigmon.esp_mac12
check(f(m(AP_MAC), m(AP_MAC)), 'an access point is in its own family')
check(f(m(AP_MAC), m(AP_BSSID)), 'a locally administered BSSID of it')
check(f(m(AP_MAC), m('74:AC:B9:10:20:3F')), 'the radios numbered in the low nibble')
check(not f(m(AP_MAC), m('74:AC:B9:10:20:40')), 'another high nibble of the last octet')
check(not f(m(AP_MAC), m('74:AC:B9:10:21:30')), 'another hardware octet')
check(not f(m(AP_MAC), m('84:AC:B9:10:20:30')), 'another high nibble of the first octet, not locally administered')
check(f(m(AP_MAC), m('7E:AC:B9:10:20:30')), 'locally administered, the same high nibble')
check(not f(m(AP_MAC), m('75:AC:B9:10:20:30')), 'a multicast one')
check(not f(m('000000000000'), m('000000000000')), 'the zero address')

detail = {'checked': time.time(), 'aps': [
    {'name': 'Hall AP', 'mac': AP_MAC.lower(), 'model': 'U7 Pro', 'clients': 2, 'radios': [{'band': '2.4', 'channel': 6}],
     'bssids': [{'bssid': '76:ac:b9:10:20:32', 'channel': 6}]},
    {'name': 'Garden AP', 'mac': AP2_MAC.lower(), 'model': 'U7 Pro', 'clients': 0, 'radios': []}],
    'ssids': [{'name': 'HomeNet', 'security': 'wpa2', 'enabled': True}], 'controller': {'name': 'ctl'}}
clients = [{'name': "Jana's phone", 'mac': PHONE, 'ssid': 'HomeNet', 'ap': 'Hall AP', 'wired': False, 'kind': 'WIRELESS'},
           {'name': '', 'mac': LAPTOP, 'ssid': 'HomeNet', 'wired': False, 'kind': 'WIRELESS'}]

print('whose an address is')
idx = zigmon.wifi_own_index(detail, clients, {LAPTOP: 'Study laptop'})
w = zigmon.wifi_own_whose(idx, PHONE.upper())
check(w and w['what'] == 'device' and w['name'] == "Jana's phone" and w.get('ssid') == 'HomeNet', 'the phone: %r' % w)
w = zigmon.wifi_own_whose(idx, LAPTOP)
check(w and w['name'] == 'Study laptop', 'a device without a name on the controller takes the one remembered: %r' % w)
w = zigmon.wifi_own_whose(idx, '76:AC:B9:10:20:32')
check(w and w['what'] == 'ap' and w['name'] == 'Hall AP' and w['mac'] == AP_MAC, 'an exact BSSID: %r' % w)
w = zigmon.wifi_own_whose(idx, AP_BSSID)
check(w and w['what'] == 'ap' and w['mac'] == AP_MAC, 'a BSSID of its family: %r' % w)
check(zigmon.wifi_own_whose(idx, STRANGER) is None, 'a stranger is nobody\'s')
check(zigmon.wifi_own_whose(idx, 'FF:FF:FF:FF:FF:FF') is None, 'broadcast is nobody\'s')
check(zigmon.wifi_own_whose(idx, '') is None and zigmon.wifi_own_whose(None, PHONE) is None, 'nothing')

d = zigmon.Daemon()
d.notify = lambda *a, **k: None
d.wifi.update({'detail': detail, 'clients_list': clients, 'checked': time.time(), 'ok': True,
               'names': {LAPTOP: 'Study laptop'}})
d.store.set_meta('wifi', json.dumps({'enabled': True, 'host': '127.0.0.1', 'port': 9, 'method': 'official', 'api_key': 'x' * 8}))
GW = 'a1b2c3d4e5f6'
d.store.set_meta('esp_gateways', json.dumps([{'id': GW, 'name': 'Attic', 'enabled': True,
                                               'described': {'modules': [{'id': 'wifisniff'}]}}]))
rt = d._esp_rt_of(GW)
rt['online'] = True
# (5.66.2) as the firmware sends them (mod_wifisniff.cpp fill(): the reading is 'value'), through the daemon's own check
rt['states'] = {eid: zigmon.esp_clean_state(raw) for eid, raw in {
    'wifisniff.aps': {'value': 31, 'attrs': {'hidden': 2}, 'available': True, 'busy': False, 'last': None},
    'wifisniff.stations': {'value': 57, 'attrs': {'randomised': 20}, 'available': True, 'busy': False, 'last': None},
    'wifisniff.busiest': {'value': 6, 'attrs': {'util': 41}, 'available': True, 'busy': False, 'last': None},
    'wifisniff.quietest': {'value': 11, 'attrs': {'util': 3}, 'available': True, 'busy': False, 'last': None},
    'wifisniff.own_util': {'value': 18.5, 'attrs': {'channel': 1}, 'available': True, 'busy': False, 'last': None},
    'wifisniff.alerts': {'value': 4, 'attrs': {'last_kind': 'deauth_flood'}, 'available': True, 'busy': False,
                         'last': None}}.items()}
pushed = []
d._ntf_push = lambda dev, kind, k, what, extra: pushed.append(extra)
row = {'id': GW, 'name': 'Attic', 'enabled': True}

print('a deauthentication flood at your phone')
d._esp_wifi_alert(row, {'kind': 'deauth_flood', 'level': 'warn', 'mac': STRANGER.upper(), 'target': PHONE.upper(),
                        'channel': 6, 'text': 'deauthentication flood from %s on channel 6' % STRANGER.upper()})
sec = [a for a in d.sec_alerts() if a.get('source') == 'wifi']
check(len(sec) == 1, 'one security alert: %r' % sec)
a = sec[-1] if sec else {}
check("against your device Jana's phone (HomeNet)" in a.get('text', ''), 'the text says whose: %r' % a.get('text'))
check(a.get('severity') == 'high', 'an attack on your device is high: %r' % a.get('severity'))
check(a.get('gateway') == 'Attic', 'the sniffer: %r' % a.get('gateway'))
check((a.get('mine') or [{}])[0].get('role') == 'target' and a['mine'][0].get('name') == "Jana's phone", 'mine: %r' % a.get('mine'))
st = [x for x in d.active_alerts() if x.get('kind') == 'deauth_flood']
check(len(st) == 1 and st[0].get('mine') == 'device', 'a standing alert, yours: %r' % d.active_alerts())
ev = d.store.events(limit=5, kind='security')
check(ev and ev[0].get('level') == 'crit', 'the event is critical: %r' % (ev[:1],))
al = (pushed[-1] if pushed else {}).get('alert') or {}
check(al.get('mine') is True and al.get('title') == 'Wi-Fi attack on your device' and al.get('kind') == 'deauth_flood',
      'the desktop app\'s card: %r' % al)
check(not ADDRESS.search(json.dumps(pushed[-1] if pushed else {})), 'an address went to the app: %r' % pushed[-1:])

print('the same again within 5 minutes: nothing new; your laptop from the same address: a second one')
n = len(pushed)
d._esp_wifi_alert(row, {'kind': 'deauth_flood', 'level': 'warn', 'mac': STRANGER.upper(), 'target': PHONE.upper(), 'channel': 6})
check(len(pushed) == n and len([a for a in d.sec_alerts() if a.get('source') == 'wifi']) == 1, 'held for 5 minutes')
d._esp_wifi_alert(row, {'kind': 'deauth_flood', 'level': 'warn', 'mac': STRANGER.upper(), 'target': LAPTOP.upper(), 'channel': 6})
check(len([a for a in d.sec_alerts() if a.get('source') == 'wifi']) == 2, 'a second device of yours is a second alert')

print('your access point attacked (its BSSID in the alert)')
d._esp_wifi_alert(row, {'kind': 'own_deauth', 'level': 'crit', 'mac': AP_BSSID, 'target': 'FF:FF:FF:FF:FF:FF', 'channel': 6,
                        'text': 'deauthentication storm against your access point %s' % AP_BSSID})
a = [a for a in d.sec_alerts() if a.get('kind') == 'own_deauth'][-1:]
a = a[0] if a else {}
check('against your access point Hall AP' in a.get('text', '') and (a.get('mine') or [{}])[0].get('role') == 'ap',
      'the access point: %r' % a)
al = (pushed[-1] if pushed else {}).get('alert') or {}
check(al.get('title') == 'Wi-Fi attack on your access point', 'its card: %r' % al)

print('probes sent in the name of your phone: said, not raised')
n_alerts = len(d.active_alerts())
d._esp_wifi_alert(row, {'kind': 'probe_flood', 'level': 'warn', 'mac': PHONE.upper(), 'channel': 1})
a = [a for a in d.sec_alerts() if a.get('kind') == 'probe_flood'][-1:]
a = a[0] if a else {}
check("sent as your device Jana's phone" in a.get('text', '') and a.get('severity') == 'medium', 'sent as: %r' % a)
check(len(d.active_alerts()) == n_alerts, 'a flood of probes from your own phone is not a standing alert')

print('strangers only: as before')
d._esp_wifi_alert(row, {'kind': 'beacon_flood', 'level': 'warn', 'mac': STRANGER.upper(), 'channel': 11,
                        'text': 'beacon flood from %s' % STRANGER.upper()})
a = [a for a in d.sec_alerts() if a.get('kind') == 'beacon_flood'][-1:]
a = a[0] if a else {}
check(a.get('text', '').endswith('beacon flood from %s' % STRANGER.upper()) and 'mine' not in a and a.get('severity') == 'medium',
      'a stranger\'s flood: %r' % a)

print('the WiFi tab\'s state')
sn = d.wifi_detail_state().get('sniffer') or {}
check(sn.get('mine') == 3, 'three attacks on yours: %r' % sn.get('mine'))
check(len(sn.get('alerts') or []) == 5 and sn['alerts'][0]['kind'] == 'beacon_flood', 'newest first: %r' % [x['kind'] for x in sn.get('alerts') or []])
check(sn.get('hit') == {PHONE: 1, LAPTOP: 1, AP_MAC.lower(): 1}, 'the addresses hit: %r' % sn.get('hit'))
g = (sn.get('gateways') or [{}])[0]
check(g.get('name') == 'Attic' and g.get('aps') == 31 and g.get('stations') == 57 and g.get('busiest') == 6
      and g.get('busiest_util') == 41 and g.get('alerts') == 4 and g.get('last_kind') == 'deauth_flood' and g.get('online'),
      'the sniffer: %r' % g)

print('the app\'s Network security topic: names only')
top = d._ntf_topic_security()
mine = top.get('mine') or []
check(len(mine) == 3 and {x['name'] for x in mine} == {"Jana's phone", 'Study laptop', 'Hall AP'}, 'mine: %r' % mine)
check(any(x['what'] == 'ap' for x in mine) and all(x.get('gateway') == 'Attic' for x in mine), 'what and who heard it: %r' % mine)
check(not ADDRESS.search(json.dumps(mine)), 'an address in the topic: %r' % mine)

print('the page')
d.account_add('owner', 'admin', 'owner pass 12', must_change=False, quiet=True)
api = zigmon.ApiServer(d)
api.start()
time.sleep(0.3)
req = urllib.request.Request('http://127.0.0.1:%d/api/auth/login' % API_PORT,
                             data=json.dumps({'name': 'owner', 'password': 'owner pass 12'}).encode(),
                             headers={'X-Zigmon-Token': d.token, 'Content-Type': 'application/json',
                                      'X-Zigmon-Client': '192.168.40.10'}, method='POST')
with urllib.request.urlopen(req, timeout=30) as r:
    S = json.loads(r.read()).get('token') or ''
shutil.copytree(os.environ.get('REVIEW566_WEB') or (HERE / 'web'), W / 'web')
api_php = (W / 'web' / 'zigmon-api.php').read_text()
api_php = api_php.replace("const ZIGMON_PORT  = 9849;", "const ZIGMON_PORT  = %d;" % API_PORT)
api_php = api_php.replace("const ZIGMON_TOKEN = '/run/zigmon/api-token';", "const ZIGMON_TOKEN = '%s';" % (W / 'token'))
(W / 'web' / 'zigmon-api.php').write_text(api_php)
php = subprocess.Popen(['php', '-S', '127.0.0.1:%d' % PHP_PORT, str(W / 'web' / 'index.php')], cwd=str(W / 'web'),
                       stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, stdin=subprocess.DEVNULL,
                       env=dict(os.environ, PHP_CLI_SERVER_WORKERS='4'))
PROCS.append(php)
for _ in range(50):
    try:
        socket.create_connection(('127.0.0.1', PHP_PORT), 0.2).close()
        break
    except OSError:
        time.sleep(0.1)
SHOTS = os.environ.get('SHOTS') or str(W / 'shots')
os.makedirs(SHOTS, exist_ok=True)
js = r'''
const { chromium } = require('playwright');
const PORT = %(port)d, SH = %(shots)s, S = %(s)s;
(async () => {
  const b = await chromium.launch();
  const out = {};
  for (const [label, vp] of [['desk', {width: 1400, height: 900}], ['phone', {width: 420, height: 880}]]) {
    const ctx = await b.newContext({viewport: vp});
    await ctx.addCookies([{name: 'zigmon_session', value: S, url: 'http://127.0.0.1:' + PORT + '/'}]);
    const p = await ctx.newPage();
    const errors = [];
    p.on('pageerror', e => errors.push(String(e)));
    await p.goto('http://127.0.0.1:' + PORT + '/#wifi/security');
    await p.waitForSelector('#wifi-sec .wsec-hero', {timeout: 20000}).catch(() => {});
    await p.waitForTimeout(800);
    const r = await p.evaluate(() => {
      const q = s => document.querySelector(s);
      const part = q('#wifi-sec-part');
      const box = e => { if (!e) return null; const b = e.getBoundingClientRect(); return {x: b.x, y: b.y, w: b.width, h: b.height, r: b.right}; };
      return {
        shown: part && !part.classList.contains('sub-off') && part.getBoundingClientRect().height > 0,
        btn: !!q('#wifi-sub-security') && !q('#wifi-sub-security').hidden && q('#wifi-sub-security').classList.contains('on'),
        count: (q('#wifi-n-security') || {}).textContent, countCrit: !!q('#wifi-n-security.crit'),
        hero: (q('.wsec-hero h3') || {}).textContent, heroCrit: !!q('.wsec-hero.crit'),
        gws: document.querySelectorAll('.wsec-gw').length, gwText: (q('.wsec-gw') || {}).innerText || '',
        rows: document.querySelectorAll('.wsec-row').length, mineRows: document.querySelectorAll('.wsec-row.mine').length,
        chips: Array.from(document.querySelectorAll('.wsec-chip')).map(c => c.textContent),
        fromChips: document.querySelectorAll('.wsec-chip.from').length,
        firstMine: (q('.wsec-row.mine .wsec-text') || {}).innerText || '',
        hero_box: box(q('.wsec-hero')), page_w: document.documentElement.clientWidth,
        overflow: Array.from(document.querySelectorAll('#wifi-sec *')).filter(e => e.getBoundingClientRect().right > document.documentElement.clientWidth + 1).length,
      };
    });
    await p.screenshot({path: SH + '/security-' + label + '.png', fullPage: false});
    await p.evaluate(() => { const e = document.querySelector('#wifi-sec-part'); e.scrollTop = e.scrollHeight; window.scrollTo(0, document.body.scrollHeight); });
    await p.waitForTimeout(200);
    await p.screenshot({path: SH + '/security-list-' + label + '.png', fullPage: false});
    // only yours
    await p.click('.wsec-only input');
    await p.waitForTimeout(300);
    r.onlyRows = await p.evaluate(() => document.querySelectorAll('.wsec-row').length);
    r.onlyAllMine = await p.evaluate(() => Array.from(document.querySelectorAll('.wsec-row')).every(x => x.classList.contains('mine')));
    await p.click('.wsec-only input');
    // the access points: the tile of the one attacked is marked; the devices: the phone's row
    await p.click('#wifi-subs button[data-sub="aps"]');
    await p.waitForTimeout(800);
    r.apMarks = await p.evaluate(() => Array.from(document.querySelectorAll('#wifi-tiles .wsec-mark')).map(m => m.textContent));
    await p.screenshot({path: SH + '/aps-' + label + '.png', fullPage: false});
    await p.click('#wifi-subs button[data-sub="clients"]');
    await p.waitForTimeout(800);
    r.clientMarks = await p.evaluate(() => document.querySelectorAll('#wifi-client-table .wsec-mark').length);
    r.errors = errors;
    out[label] = r;
    await ctx.close();
  }
  console.log(JSON.stringify(out));
  await b.close();
})().catch(e => { console.log(JSON.stringify({fatal: String(e)})); process.exit(0); });
''' % {'port': PHP_PORT, 'shots': json.dumps(SHOTS), 's': json.dumps(S)}
(W / 'run.js').write_text(js)
try:
    res = subprocess.run(['node', str(W / 'run.js')], capture_output=True, text=True, timeout=300, cwd=str(W))
    got = json.loads((res.stdout.strip().splitlines() or ['{}'])[-1])
except Exception as e:                                       # noqa: BLE001
    got = {'fatal': repr(e)}
check('fatal' not in got, 'the browser: %r' % got.get('fatal'))
for label in ('desk', 'phone'):
    r = got.get(label) or {}
    check(r.get('shown') and r.get('btn'), '%s: the Security part is not shown: %r' % (label, r))
    check(r.get('count') == '3' and r.get('countCrit'), '%s: its count: %r' % (label, r.get('count')))
    check(r.get('heroCrit') and '3 attacks on your devices' in (r.get('hero') or ''), '%s: the verdict: %r' % (label, r.get('hero')))
    check(r.get('gws') == 1 and '31' in r.get('gwText', '') and 'ch 6' in r.get('gwText', ''), '%s: the sniffer card: %r' % (label, r.get('gwText')))
    check(r.get('rows') == 5 and r.get('mineRows') == 3, '%s: the rows: %r / %r' % (label, r.get('rows'), r.get('mineRows')))
    check(any("against your device Jana's phone" in c for c in r.get('chips') or [])
          and any('against your access point Hall AP' in c for c in r.get('chips') or []) and r.get('fromChips') == 1,
          '%s: the chips: %r' % (label, r.get('chips')))
    check(' - against' not in r.get('firstMine', ''), '%s: ZIGMon\'s words twice (text and chip): %r' % (label, r.get('firstMine')))
    check(r.get('onlyRows') == 3 and r.get('onlyAllMine'), '%s: only yours: %r' % (label, r.get('onlyRows')))
    check(r.get('apMarks') == ['attacked once today'], '%s: the access point tile: %r' % (label, r.get('apMarks')))
    check(r.get('clientMarks') == 2, '%s: the device rows: %r' % (label, r.get('clientMarks')))
    check(r.get('overflow') == 0, '%s: something sticks out of the page: %r' % (label, r.get('overflow')))
    check(not r.get('errors'), '%s: page errors: %r' % (label, r.get('errors')))
print('  screenshots in ' + SHOTS)

for p in PROCS:
    p.terminate()
try:
    api.stop()
except Exception:                                            # noqa: BLE001
    pass
print('review566_wifi_mine: %s' % ('FAILED (%d)' % len(bad) if bad else 'all good'))
os._exit(1 if bad else 0)
