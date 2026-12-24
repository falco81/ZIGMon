#!/usr/bin/env python3
"""The dashboard's side of the Bluetooth sniffer (module blesniff, ZIGMon 5.87), drawn in Chromium:

  * WiFi -> Bluetooth (#wifi/bluetooth), the Security part's twin: there once a gateway has the Bluetooth sniffer on, its
    count the serious alerts (red); the verdict (red with serious ones), the numbers (serious, alerts, devices heard,
    trackers now), a card per sniffer (devices, randomised, trackers, adverts / s, alerts, the last one; "a tracker
    separated from its owner" in red), the alerts of the last 24 hours newest first with their kind as a pill, the
    gateway's words without "ESP32 gateway ..., Bluetooth:", "only the serious ones"; a row opens it in Alerts;
  * Settings -> Alerts -> the band: a "Bluetooth security" group with its icon and its four switches, how many stand;
  * the gateway sheet's module icon (Bluetooth's rune), the Sensors page's look of its sensors;
  * desktop (1400 px) and phone (390 px): nothing runs off sideways, nothing thrown. Screenshots into $ZIGMON_SHOTS or
    a scratch folder.

    TMPDIR=/tmp/claude-0/esptmp python3 test/review587_blesniff_ui.py < /dev/null

Needs php and Playwright's Chromium; without them it says it skipped. Fails before 5.87 (no Bluetooth part, no group).
Ports 21589 (the API), 21590 (php) and 21591 (the fake gateway). Every name and address here is made up.
"""
import json
import os
import shutil
import socket
import subprocess
import sys
import tempfile
import threading
import time
import urllib.error
import urllib.request
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(HERE / 'test'))
W = Path(tempfile.mkdtemp(prefix='zigmon-blesniff-ui-'))
API_PORT, PHP_PORT, GW_PORT = 21589, 21590, 21591
SHOTS = Path(os.environ.get('ZIGMON_SHOTS') or tempfile.mkdtemp(prefix='zigmon-blesniff-shots-'))
bad = []
PROCS = []


def check(ok, what):
    print(('ok    ' if ok else 'FAIL  ') + what)
    if not ok:
        bad.append(what)


def sh(cmd, **kw):
    return subprocess.run(cmd, capture_output=True, text=True, stdin=subprocess.DEVNULL, **kw)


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


if not shutil.which('php'):
    print('SKIPPED: no php here')
    sys.exit(0)

sys.argv = ['zigmon']
sys.path.insert(0, str(HERE))
import zigmon                                               # noqa: E402
import mockesp_blesniff                                     # noqa: E402

zigmon.log = lambda *a, **k: None
zigmon.load_config()
(W / 'state').mkdir()
zigmon.CONFIG.update({
    'db_file': str(W / 'z.db'), 'api_port': API_PORT, 'api_host': '127.0.0.1', 'token_file': str(W / 'token'),
    'pin': '', 'sensors': [], 'plugs': [], 'mqtt_host': '', 'log_file': '', 'state_dir': str(W / 'state'),
    'debug': 0, 'blacklist': 0, 'public_view': False, 'deck_dir': str(W / 'nodeck'), 'heating_enforce': 'never'})
d = zigmon.Daemon()
d.notify = lambda *a, **k: None
d.ESP_WAIT_S = 1
d.ESP_BACKOFF_S = (0.2, 0.5)
d.ESP_CERT_BACKOFF_S = 0.5
d.ESP_HELLO_S = 2
d.ESP_RESULT_S = 8
GW_ID = 'c0ffee587101'
gw = mockesp_blesniff.BleSniffGateway(GW_PORT, name='Hall', gw_id=GW_ID).start()
threading.Thread(target=d.rule_worker, daemon=True).start()
api = zigmon.ApiServer(d)
api.start()
time.sleep(0.3)


def call(path, body=None, session=None):
    headers = {'X-Zigmon-Token': d.token, 'Content-Type': 'application/json', 'X-Zigmon-Client': '192.168.40.10'}
    if session:
        headers['X-Zigmon-Session'] = session
    req = urllib.request.Request('http://127.0.0.1:%d%s' % (API_PORT, path), headers=headers,
                                 data=json.dumps(body).encode() if body is not None else None)
    try:
        with urllib.request.urlopen(req, timeout=60) as r:
            return r.status, json.loads(r.read() or b'{}')
    except urllib.error.HTTPError as e:
        return e.code, json.loads(e.read() or b'{}')


try:
    d.account_add('owner', 'admin', 'owner pass 12', must_change=False, quiet=True)
    S = call('/api/auth/login', {'name': 'owner', 'password': 'owner pass 12'})[1].get('token') or ''
    check(bool(S), 'signed in')
    gw.new_code()
    code, out = call('/api/esp', {'action': 'pair', 'address': '127.0.0.1:%d' % GW_PORT, 'code': gw.code[0],
                                  'fingerprint': gw.fingerprint, 'confirmed': True}, S)
    check(code == 200, 'paired: %s %r' % (code, out))
    gwv = lambda: next((g for g in call('/api/esp', session=S)[1].get('gateways') or [] if g['id'] == GW_ID), {})
    check(until(lambda: gwv().get('online') is True, 10), 'online')
    call('/api/esp', {'action': 'detect', 'id': GW_ID}, S)
    code, out = call('/api/esp', {'action': 'module', 'id': GW_ID, 'module': 'blesniff', 'on': True}, S)
    check(code == 200 and gw.bs_on, 'the Bluetooth sniffer on: %s %r' % (code, out))
    until(lambda: 'esp:%s:blesniff.alerts' % GW_ID in {e['id'] for e in d.status()['esp']['entities']}, 8)
    gw.bs_push()
    have = hasattr(d, 'ble_sniffer_state')
    check(have, 'zigmon has the Bluetooth sniffers\' state')
    if have:
        check(until(lambda: (d.ble_sniffer_state()['gateways'] or [{}])[0].get('trackers') == 2, 8), 'its numbers arrived')
    gw.bs_alert('adv_flood', 'warn', count=88, text='Bluetooth advertising flood: 88 new addresses in 10 s')
    time.sleep(0.4)
    gw.bs_alert('ble_spam', 'crit', count=37, text='Bluetooth popup spam: 37 addresses in 10 s (Apple pairing popups)')
    time.sleep(0.4)
    gw.bs_alert('tracker_following', 'crit', mac='DE:AD:BE:EF:00:01',
                text='Unknown AirTag (separated from its owner) near the gateway for 23 min, signal -61 dBm')
    until(lambda: len([a for a in d.sec_alerts() if a.get('source') == 'ble']) == 3, 8)

    shutil.copytree(HERE / 'web', W / 'web')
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
    SHOTS.mkdir(parents=True, exist_ok=True)
    js = r'''
const { chromium } = require('playwright');
const job = %(job)s;
(async () => {
  let b;
  try { b = await chromium.launch(); } catch (e) { b = await chromium.launch({executablePath: '/usr/bin/google-chrome'}); }
  const r = {errors: []};
  for (const shot of [{n: 'desktop', w: 1400, h: 1000}, {n: 'phone', w: 390, h: 844}]) {
    const ctx = await b.newContext({viewport: {width: shot.w, height: shot.h}, colorScheme: 'dark'});
    await ctx.addCookies([{name: 'zigmon_session', value: job.s, url: 'http://127.0.0.1:' + job.port + '/'}]);
    const p = await ctx.newPage();
    p.on('pageerror', e => r.errors.push(String(e)));
    await p.goto('http://127.0.0.1:' + job.port + '/#wifi/bluetooth');
    await p.waitForTimeout(3000);
    const look = () => p.evaluate(() => {
      const q = (s, root) => (root || document).querySelector(s);
      const qa = (s, root) => Array.from((root || document).querySelectorAll(s));
      const btn = q('#wifi-sub-ble'), host = q('#wifi-ble'), part = q('#wifi-ble-part');
      const hero = q('#wifi-ble .wsec-hero');
      const card = q('#wifi-ble .wsec-gw');
      return {
        btn: btn ? {shown: !btn.hidden && btn.offsetParent !== null, on: btn.classList.contains('on'), text: btn.textContent,
                    n: (q('#wifi-n-ble') || {}).textContent, crit: q('#wifi-n-ble').classList.contains('crit'),
                    icon: (q('#wifi-sub-ble .ic svg path') || {getAttribute: () => ''}).getAttribute('d')} : null,
        partShown: !!part && !part.classList.contains('sub-off'),
        hero: hero ? {cls: hero.className, title: (q('h3', hero) || {}).textContent, nums: qa('.wsec-num', hero).map(x => x.textContent)} : null,
        card: card ? {text: card.textContent, cells: qa('.grid > div', card).map(x => x.textContent), knows: (q('.knows', card) || {}).className} : null,
        rows: qa('#wifi-ble .wsec-row').map(x => ({cls: x.className, kind: (q('.wsec-kind', x) || {}).textContent,
                                                    pill: (q('.wsec-kind', x) || {}).className, text: (q('.wsec-text', x) || {}).textContent})),
        wide: document.documentElement.scrollWidth, view: window.innerWidth,
        over: qa('body *').filter(e => e.getBoundingClientRect().right > window.innerWidth + 1 && e.offsetParent !== null)
          .slice(0, 6).map(e => e.tagName + '#' + e.id + '.' + String(e.className).slice(0, 30)),
        hostWide: host ? host.scrollWidth <= host.clientWidth + 1 : false,
      };
    });
    r[shot.n] = await look();
    await p.screenshot({path: job.dir + '/ble-' + shot.n + '.png', fullPage: shot.n === 'phone'});
    if (shot.n === 'desktop') {
      await p.click('#wifi-ble .wsec-only input');
      await p.waitForTimeout(300);
      r.only = (await look()).rows.length;
      await p.click('#wifi-ble .wsec-only input');
      await p.waitForTimeout(300);
      await p.click('#wifi-ble .wsec-row');
      await p.waitForTimeout(800);
      r.opened = await p.evaluate(() => ({hash: location.hash, open: !document.querySelector('#attnback').hidden,
                                           hl: (document.querySelector('#attnbody .attn-item.sec-hl') || {}).textContent || ''}));
      await p.evaluate(() => { document.querySelector('#attnback').hidden = true; });
      // the gateway sheet's and the Sensors page's looks
      r.maps = await p.evaluate(() => ({ic: ESP_MOD_IC.blesniff, svg: !!ESP_SVG[ESP_MOD_IC.blesniff], mod: ESP_MOD.blesniff || '',
        look: espLook({type: 'sensor', entity: 'blesniff.trackers', module: 'blesniff'}),
        cat: espCategory({id: 'esp:c0ffee587101:blesniff.alerts', kind: 'sensor', values: {}}),
        cat2: espCategory({id: 'esp:c0ffee587101:blesniff.devices', kind: 'sensor', values: {}}),
        words: ARRANGE_KIND_WORDS.btsniff, bandIcon: ALERT_BAND_ICON['Bluetooth security'], icons: !!ICONS.bluetooth}));
    }
    await p.goto('about:blank');
    await p.goto('http://127.0.0.1:' + job.port + '/#control/msg-alerts');
    await p.waitForTimeout(2500);
    r[shot.n + '_band'] = await p.evaluate(() => {
      const g = Array.from(document.querySelectorAll('#alertband-kinds .abk-g')).find(x => /Bluetooth security/.test((x.querySelector('.abk-h') || {}).textContent || ''));
      if (!g) return {groups: Array.from(document.querySelectorAll('#alertband-kinds .abk-h')).map(x => x.textContent)};
      g.scrollIntoView({block: 'center'});
      const rect = g.getBoundingClientRect();
      if (!rect.width) return {head: 'not shown: ' + location.hash};
      return {head: g.querySelector('.abk-h').textContent, icon: (g.querySelector('.abk-h svg path') || {getAttribute: () => ''}).getAttribute('d'),
              rows: Array.from(g.querySelectorAll('.abk-r')).map(x => ({t: (x.querySelector('.t') || {}).textContent, off: x.classList.contains('off'),
                                                                          tags: x.querySelector('.tags').textContent,
                                                                          sw: !!x.querySelector('input[type=checkbox]')})),
              fits: rect.right <= window.innerWidth + 1,
              over: Array.from(document.querySelectorAll('body *')).filter(e => e.getBoundingClientRect().right > window.innerWidth + 1 && e.offsetParent !== null)
                .slice(0, 6).map(e => e.tagName + '#' + e.id + '.' + String(e.className).slice(0, 30)), wide: document.documentElement.scrollWidth, view: window.innerWidth};
    });
    await p.screenshot({path: job.dir + '/ble-band-' + shot.n + '.png'});
    await ctx.close();
  }
  console.log(JSON.stringify(r));
  await b.close();
})().catch(e => { console.log(JSON.stringify({error: String(e)})); });
'''
    npm_root = sh(['npm', 'root', '-g']).stdout.strip()
    (W / 'page.js').write_text(js % {'job': json.dumps({'s': S, 'port': PHP_PORT, 'dir': str(SHOTS)})})
    got = sh(['node', str(W / 'page.js')], timeout=300, env=dict(os.environ, NODE_PATH=npm_root))
    try:
        r = json.loads(got.stdout.strip().splitlines()[-1])
    except (ValueError, IndexError):
        r = {'error': (got.stdout + got.stderr)[-400:]}
    if r.get('error') and ('Executable doesn' in r['error'] or 'Cannot find module' in r['error']):
        print('SKIPPED (no browser here): %s' % r['error'][:200])
    else:
        check(not r.get('error'), 'the page: %r' % r.get('error'))
        for n in ('desktop', 'phone'):
            x = r.get(n) or {}
            b = x.get('btn') or {}
            check(b.get('shown') and b.get('on') and 'Bluetooth' in (b.get('text') or ''), '%s: WiFi -> Bluetooth shown and chosen: %r' % (n, b))
            check(b.get('n') == '2' and b.get('crit') and b.get('icon'), '%s: its count the serious ones, red, its icon: %r' % (n, b))
            check(x.get('partShown'), '%s: the Bluetooth part is the one shown' % n)
            h = x.get('hero') or {}
            check('crit' in (h.get('cls') or '') and h.get('title') == '2 serious Bluetooth alerts in the last 24 hours',
                  '%s: the verdict: %r' % (n, h))
            check(h.get('nums') == ['2serious', '3alerts, 24 h', '57devices heard', '2trackers now'], '%s: the numbers: %r' % (n, h.get('nums')))
            c = x.get('card') or {}
            check('Hall' in (c.get('text') or '') and 'listening' in c['text'] and c.get('cells', [])[:5] == [
                '57devices heard', '31randomised', '2trackers now', '42adverts / s', '3alerts since start'],
                '%s: the sniffer\'s card: %r' % (n, c.get('cells')))
            check('crit' in (c.get('knows') or '') and 'separated from its owner' in c.get('text', ''), '%s: a separated tracker said in red: %r'
                  % (n, c.get('knows')))
            rows = x.get('rows') or []
            check([w['kind'] for w in rows] == ['Tracker following', 'Popup spam', 'Advertising flood'], '%s: the alerts, newest first: %r'
                  % (n, [w.get('kind') for w in rows]))
            check(rows and 'high' in rows[0]['pill'] and 'medium' in rows[2]['pill'] and 'mine' in rows[0]['cls'] and 'mine' not in rows[2]['cls'],
                  '%s: high red and marked, medium orange: %r' % (n, [(w['pill'], w['cls']) for w in rows]))
            check(rows and rows[0]['text'].startswith('Unknown AirTag') and 'heard by Hall' in rows[0]['text'] and 'ESP32 gateway' not in rows[0]['text'],
                  '%s: the gateway\'s words: %r' % (n, rows[0]['text'] if rows else None))
            check(x.get('wide', 9999) <= x.get('view', 0) + 1 and x.get('hostWide'), '%s: no sideways scroll: %r/%r %r' % (n, x.get('wide'), x.get('view'), x.get('over')))
            g = r.get(n + '_band') or {}
            check(g.get('head', '').startswith('Bluetooth security') and '3 of 4 on the band' in g.get('head', '') and g.get('icon'),
                  '%s: Settings -> Alerts: the Bluetooth security group with its icon: %r' % (n, g.get('head') or g))
            check([w['t'] for w in g.get('rows') or []] == ['An unknown tracker following', 'Bluetooth popup spam',
                                                             'A device using your device\'s name', 'Other critical Bluetooth alerts']
                  and [w['off'] for w in g['rows']] == [False, False, False, True] and all(w['sw'] for w in g['rows']),
                  '%s: its four switches: %r' % (n, g.get('rows')))
            check('1 standing' in (g.get('rows') or [{}])[0].get('tags', '') and '1 standing' in g['rows'][1]['tags'], '%s: what stands: %r'
                  % (n, [w.get('tags') for w in g.get('rows') or []]))
            check(g.get('fits') and g.get('wide', 9999) <= g.get('view', 0) + 1, '%s: the group fits: %r' % (n, g))
        check(r.get('only') == 2, '"only the serious ones": %r' % r.get('only'))
        o = r.get('opened') or {}
        check(o.get('open') and 'Unknown AirTag' in o.get('hl', ''), 'a row opens it in Alerts, marked: %r' % o)
        m = r.get('maps') or {}
        check(m.get('ic') == 'bt' and m.get('svg') and 'Bluetooth adverts' in m.get('mod', ''), 'the gateway sheet\'s module: %r' % m)
        check((m.get('look') or {}).get('word') == 'trackers' and m.get('cat') == 'btalert' and m.get('cat2') == 'btsniff'
              and m.get('words') == 'Bluetooth sniffer', 'the Sensors page\'s look: %r' % m)
        check(m.get('bandIcon') == 'bluetooth' and m.get('icons'), 'the band\'s icon: %r' % m)
        check(not r.get('errors'), 'the page threw: %r' % r.get('errors'))
        print('screenshots: %s' % SHOTS)
finally:
    for p in PROCS:
        p.terminate()
    gw.stop() if hasattr(gw, 'stop') else None

print()
print('%d failed' % len(bad) if bad else 'all passed')
sys.exit(1 if bad else 0)
