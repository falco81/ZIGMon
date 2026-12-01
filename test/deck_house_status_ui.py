#!/usr/bin/env python3
"""The dashboard's side of the Security alerts key: #alerts/<id> - the link alert_link() makes, which the
Stream Deck key (and the Notifier) opens - shows the open security alerts in one dialog, the one it names
scrolled to and marked, the Events tab behind it filtered to security; #alerts alone, the list; an id no
longer open, the list and a word. Screenshots (desktop and phone) into $ZIGMON_SHOTS or a scratch folder.

    python3 test/deck_house_status_ui.py < /dev/null

Needs php and Playwright's Chromium (or Google Chrome); without them it says it skipped. Ports 20346-20347.
Every name and address here is made up.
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
W = Path(tempfile.mkdtemp(prefix='zigmon-alerts-ui-'))
API_PORT, PHP_PORT = 20346, 20347
SHOTS = Path(os.environ.get('ZIGMON_SHOTS') or tempfile.mkdtemp(prefix='zigmon-alerts-shots-'))
bad = []
PROCS = []


def check(ok, what):
    print(('ok    ' if ok else 'FAIL  ') + what)
    if not ok:
        bad.append(what)


def sh(cmd, **kw):
    return subprocess.run(cmd, capture_output=True, text=True, stdin=subprocess.DEVNULL, **kw)


if not shutil.which('php'):
    print('SKIPPED: no php here')
    sys.exit(0)

sys.argv = ['zigmon']
sys.path.insert(0, str(HERE))
import zigmon                                               # noqa: E402

zigmon.log = lambda *a, **k: None
zigmon.load_config()
(W / 'state').mkdir()
zigmon.CONFIG.update({
    'db_file': str(W / 'z.db'), 'api_port': API_PORT, 'api_host': '127.0.0.1', 'token_file': str(W / 'token'),
    'pin': '', 'sensors': [], 'plugs': [], 'mqtt_host': '', 'log_file': '', 'state_dir': str(W / 'state'),
    'debug': 0, 'blacklist': 0, 'public_view': False})
d = zigmon.Daemon()
d.notify = lambda *a, **k: None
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
        with urllib.request.urlopen(req, timeout=30) as r:
            return r.status, json.loads(r.read() or b'{}')
    except urllib.error.HTTPError as e:
        return e.code, json.loads(e.read() or b'{}')


try:
    d.account_add('owner', 'admin', 'owner pass 12', must_change=False, quiet=True)
    S = call('/api/auth/login', {'name': 'owner', 'password': 'owner pass 12'})[1].get('token') or ''
    check(bool(S), 'signed in')
    have = hasattr(d, 'sec_alert_open')
    check(have, 'zigmon keeps the open security alerts (sec_alert_open)')
    ids = []
    if have:
        now = time.time()
        for kind, sev, text, ago in (('probe_flood', 'medium', 'ESP32 gateway Sklep, Wi-Fi: probe flood on channel 6', 3000),
                                     ('beacon_flood', 'medium', 'ESP32 gateway Garaz, Wi-Fi: beacon flood on channel 1', 2400),
                                     ('evil_twin', 'high', 'ESP32 gateway Pracovna, Wi-Fi: evil twin of Domov from …', 600),
                                     ('deauth_flood', 'high', 'ESP32 gateway Garaz, Wi-Fi: deauthentication flood against Domov', 300),
                                     ('probe_flood', 'medium', 'ESP32 gateway Sklep, Wi-Fi: probe flood on channel 11', 120)):
            ids.append(d.sec_alert_open('wifi', kind, sev, text, ts=now - ago)['id'])
        for _ in range(50):                      # written on the writer thread: wait for all five
            st = call('/api/status', session=S)[1]
            if len(st.get('sec_alerts') or []) == 5:
                break
            time.sleep(0.1)
        check(len(st.get('sec_alerts') or []) == 5 and all(a['link'] == '#alerts/' + a['id'] for a in st['sec_alerts']),
              'the status carries them, each with its link: %r' % [a.get('link') for a in st.get('sec_alerts') or []])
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
    const look = async () => p.evaluate(() => {
      const box = document.querySelector('#attnback');
      const hl = document.querySelector('#attnbody .attn-item.sec-hl');
      const rect = hl ? hl.getBoundingClientRect() : null;
      return {open: !!box && !box.hidden, title: (document.querySelector('#attntitle') || {}).textContent || '',
              items: Array.from(document.querySelectorAll('#attnbody .attn-item')).map(x => x.textContent),
              tags: Array.from(document.querySelectorAll('#attnbody .attn-item .lvl')).map(x => x.className + ':' + x.textContent),
              hl: hl ? hl.textContent : null, inView: rect ? rect.top >= 0 && rect.bottom <= window.innerHeight : false,
              kind: (document.querySelector('#evf-kind') || {}).value || '', tab: location.hash,
              wide: document.documentElement.scrollWidth, view: window.innerWidth};
    });
    await p.goto('http://127.0.0.1:' + job.port + '/#alerts/' + job.focus);
    await p.waitForTimeout(2500);
    r[shot.n] = await look();
    await p.screenshot({path: job.dir + '/alerts-' + shot.n + '.png'});
    if (shot.n === 'desktop') {
      await p.evaluate(() => { document.querySelector('#attnback').hidden = true; location.hash = '#overview'; });
      await p.waitForTimeout(300);
      await p.evaluate(() => { location.hash = '#alerts/ffffffff'; });
      await p.waitForTimeout(800);
      r.gone = await look();
      await p.screenshot({path: job.dir + '/alerts-gone-desktop.png'});
    }
    await ctx.close();
  }
  console.log(JSON.stringify(r));
  await b.close();
})().catch(e => { console.log(JSON.stringify({error: String(e)})); });
'''
    npm_root = sh(['npm', 'root', '-g']).stdout.strip()
    focus = ids[2] if len(ids) > 2 else 'abcdef01'
    (W / 'page.js').write_text(js % {'job': json.dumps({'s': S, 'port': PHP_PORT, 'dir': str(SHOTS), 'focus': focus})})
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
            check(x.get('open') and x.get('title') == 'Security alerts', '%s: #alerts/<id> opens the open alerts: %r'
                  % (n, [x.get('open'), x.get('title')]))
            check(len(x.get('items') or []) == 5 and 'channel 11' in (x.get('items') or [''])[0] and 'Deauth flood' in x['items'][1],
                  '%s: all five, the newest first: %r' % (n, [i[:40] for i in x.get('items') or []]))
            check(x.get('hl') and 'evil twin of Domov' in x['hl'] and x.get('inView'), '%s: the one linked marked and in view: %r'
                  % (n, (x.get('hl') or '')[:60]))
            check(any(t.startswith('lvl crit:high') for t in x.get('tags') or []) and any(t.startswith('lvl warn:medium') for t in x.get('tags') or []),
                  '%s: high red, medium orange: %r' % (n, x.get('tags')))
            check(x.get('kind') == 'security', '%s: Events behind it, filtered to security: %r' % (n, x.get('kind')))
            check(x.get('wide', 9999) <= x.get('view', 0) + 1, '%s: no sideways scroll: %r/%r' % (n, x.get('wide'), x.get('view')))
        g = r.get('gone') or {}
        check(g.get('open') and len(g.get('items') or []) == 5 and not g.get('hl'), 'an alert no longer open: the list, none marked: %r'
              % [g.get('open'), len(g.get('items') or []), g.get('hl')])
        check(not r.get('errors'), 'the page threw: %r' % r.get('errors'))
        print('screenshots: %s' % SHOTS)
finally:
    for p in PROCS:
        p.terminate()
    api.stop() if hasattr(api, 'stop') else None

print()
print('%d failed' % len(bad) if bad else 'all passed')
sys.exit(1 if bad else 0)
