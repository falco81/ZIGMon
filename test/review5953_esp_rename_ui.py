#!/usr/bin/env python3
"""The Detect dialog after things were renamed on an ESP32 gateway (the page, Playwright, desktop and phone).

A fake gateway (test/mockesp.py) whose lock says what it is ("uid", esp32/PROTOCOL.md 5.3) is renamed - deleted and
added again under another name, a new entity id - and another lock, from a firmware without uid and with nothing it
reports alike, is replaced by one under another name. Detect again:
  * the renamed lock is listed once, under its new name, with "renamed from <old name>" - not as new beside one gone;
  * the other one is listed under "No longer on <gateway>" with "It is now..." - choosing the new one and Re-attach makes
    them one device (the gone one's: its history and what names it), and the list no longer has it;
  * no script error on the page.

    python3 test/review5953_esp_rename_ui.py < /dev/null
    SHOTS=/some/dir python3 test/review5953_esp_rename_ui.py < /dev/null     # keeps the screenshots

Ports 20751 (the API), 20752 (the fake gateway) and 20753 (php -S). Every name is made up.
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
W = Path(tempfile.mkdtemp(prefix='zigmon-esprenui-'))
API_PORT, GW_PORT, PHP_PORT = 20751, 20752, 20753
bad = []


def check(ok, what):
    print(('ok   ' if ok else 'FAIL ') + what)
    if not ok:
        bad.append(what)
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
import mockesp                                              # noqa: E402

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
gw = mockesp.FakeGateway(GW_PORT, led=False)
gw.entities[0]['uid'] = 'sn:FAKE0001'            # yeelock.front "Front drawer": says what it is
gw.start()
GWID = mockesp.GW_ID
api = zigmon.ApiServer(d)
api.start()
time.sleep(0.3)


def call(path, body=None, session=None):
    headers = {'X-Zigmon-Token': d.token, 'Content-Type': 'application/json', 'X-Zigmon-Client': '192.168.40.10'}
    if session:
        headers['X-Zigmon-Session'] = session
    req = urllib.request.Request('http://127.0.0.1:%d%s' % (API_PORT, path), headers=headers,
                                 data=None if body is None else json.dumps(body).encode(),
                                 method='GET' if body is None else 'POST')
    try:
        with urllib.request.urlopen(req, timeout=40) as r:
            return r.status, json.loads(r.read() or b'{}')
    except urllib.error.HTTPError as e:
        return e.code, json.loads(e.read() or b'{}')


JS = r"""
const { chromium } = require('playwright');
const cfg = JSON.parse(process.env.H_CFG);
const wait = ms => new Promise(r => setTimeout(r, ms));
const out = {bad: [], said: [], checked: 0};
const ok = (cond, what) => { out.checked++; if (!cond) out.bad.push(what); return cond; };
(async () => {
  const b = await chromium.launch();
  for (const vw of [[1440, 1400, 'desktop'], [390, 2000, 'phone']]) {
    const ctx = await b.newContext({viewport: {width: vw[0], height: vw[1]}, colorScheme: 'dark'});
    const p = await ctx.newPage();
    const errors = [];
    p.on('pageerror', e => errors.push(String(e).slice(0, 200)));
    p.setDefaultTimeout(15000);
    await p.goto(cfg.base + '/');
    await p.evaluate(async () => fetch('?api=login', {method: 'POST', credentials: 'same-origin',
      headers: {'Content-Type': 'application/json'}, body: JSON.stringify({name: 'owner', password: 'owner pass 12'})}));
    await p.goto(cfg.base + '/');
    await p.waitForFunction(() => window.STATE && STATE.status && (STATE.status.esp || {}).gateways, null, {timeout: 15000});
    await p.evaluate(gwid => { espDetect({id: gwid, name: 'Hall'}); }, cfg.gwid);
    await p.waitForSelector('.esp-found .esp-mod', {timeout: 15000});
    const W = vw[2] + ': ';
    const seen = await p.evaluate(() => {
      const rows = Array.from(document.querySelectorAll('.esp-found .esp-ent')).map(x => x.textContent);
      const gone = Array.from(document.querySelectorAll('.esp-found .esp-gone-row')).map(x => ({
        text: x.textContent, opts: Array.from(x.querySelectorAll('option')).map(o => o.value)}));
      const tag = document.querySelector('.esp-found .esp-tag.renamed');
      return {rows, gone, tag: tag ? tag.textContent : null, title: tag ? (tag.dataset.said || tag.title) : ''};
    });
    ok(seen.tag === 'renamed from Front drawer', W + 'the renamed lock says so: ' + JSON.stringify(seen));
    ok(/it was yeelock\.front/.test(seen.title), W + 'its old id in the tag\'s title: ' + seen.title);
    ok(seen.rows.filter(t => /Porch/.test(t)).length === 1 && !seen.rows.some(t => /Front drawer$/.test(t)),
       W + 'listed once, under its new name: ' + JSON.stringify(seen.rows));
    if (vw[2] === 'desktop') {
      const g = seen.gone.find(x => /Medicine cabinet/.test(x.text));
      if (ok(g, W + 'the lock that went: under No longer on: ' + JSON.stringify(seen.gone))) {
        ok(g.opts.indexOf('yeelock.shed') >= 0, W + 'what it may be now: ' + g.opts);
        ok(!seen.gone.some(x => /Front drawer/.test(x.text)), W + 'the renamed one is not gone');
        ok(await p.evaluate(() => Array.from(document.querySelectorAll('.esp-gone-row')).every(x => x.querySelector('button[data-act="gone-delete"]'))),
           W + '(5.96.1) each one gone can be deleted for good');
      }
      if (cfg.shots) await p.screenshot({path: cfg.shots + '/esp-rename-detect-' + vw[2] + '.png', fullPage: false});
      await p.evaluate(() => {
        const row = Array.from(document.querySelectorAll('.esp-gone-row')).find(x => /Medicine cabinet/.test(x.textContent));
        const s = row && row.querySelector('select');
        if (!s) return;
        s.value = 'yeelock.shed';
        s.dispatchEvent(new Event('change'));
        row.querySelector('button').click();
      });
      await p.waitForFunction(() => !Array.from(document.querySelectorAll('.esp-gone-row')).some(x => /Medicine cabinet/.test(x.textContent))
        && document.querySelector('.esp-found .esp-mod'), null, {timeout: 15000}).catch(() => {});
      const after = await p.evaluate(() => Array.from(document.querySelectorAll('.esp-gone-row')).map(x => x.textContent));
      ok(!after.some(t => /Medicine cabinet/.test(t)), W + 're-attached: no longer listed as gone: ' + JSON.stringify(after));
      // (5.96.1) Delete: asked in the row (a second click), the Detect window stays open and is read again
      const delBtn = () => Array.from(document.querySelectorAll('.esp-gone-row')).find(x => /Old shed/.test(x.textContent));
      ok(await p.evaluate(() => !!Array.from(document.querySelectorAll('.esp-gone-row')).find(x => /Old shed/.test(x.textContent))), W + 'the old shed listed as gone');
      await p.evaluate(() => Array.from(document.querySelectorAll('.esp-gone-row')).find(x => /Old shed/.test(x.textContent)).querySelector('button[data-act="gone-delete"]').click());
      ok(await p.evaluate(() => /Delete for good\?/.test(Array.from(document.querySelectorAll('.esp-gone-row')).find(x => /Old shed/.test(x.textContent)).textContent)), W + 'the first click asks in the row');
      await p.evaluate(() => Array.from(document.querySelectorAll('.esp-gone-row')).find(x => /Old shed/.test(x.textContent)).querySelector('button[data-act="gone-delete"]').click());
      await p.waitForFunction(() => !Array.from(document.querySelectorAll('.esp-gone-row')).some(x => /Old shed/.test(x.textContent)) && document.querySelector('.esp-found .esp-mod'), null, {timeout: 15000}).catch(() => {});
      ok(await p.evaluate(() => !Array.from(document.querySelectorAll('.esp-gone-row')).some(x => /Old shed/.test(x.textContent)) && !!document.querySelector('.esp-found .esp-mod')),
         W + 'deleted: gone from the list, the Detect window still open');
    } else if (cfg.shots) {
      await p.screenshot({path: cfg.shots + '/esp-rename-detect-' + vw[2] + '.png', fullPage: false});
    }
    // the dialog fits: nothing wider than the viewport
    const wide = await p.evaluate(() => {
      const m = document.querySelector('.esp-found');
      return m ? Math.round(m.getBoundingClientRect().right) : 0;
    });
    ok(wide <= vw[0], W + 'the dialog fits the width: ' + wide);
    ok(errors.length === 0, W + 'script errors: ' + errors.join(' | '));
    await ctx.close();
  }
  await b.close();
  console.log(JSON.stringify(out));
  process.exit(0);
})().catch(e => { out.bad.push('the script: ' + e); console.log(JSON.stringify(out)); process.exit(0); });
"""

php = None
try:
    d.account_add('owner', 'admin', 'owner pass 12', must_change=False, quiet=True)
    S = call('/api/auth/login', {'name': 'owner', 'password': 'owner pass 12'})[1].get('token') or ''
    ADDR = '127.0.0.1:%d' % GW_PORT
    code, out = call('/api/esp', {'action': 'probe', 'address': ADDR}, S)
    code, out = call('/api/esp', {'action': 'pair', 'address': ADDR, 'code': gw.new_code(), 'fingerprint': out.get('fingerprint'),
                                  'confirmed': True, 'name': 'Hall'}, S)
    check(code == 200, 'pairing: %s %r' % (code, out))
    code, out = call('/api/esp', {'action': 'detect', 'id': GWID}, S)
    check(code == 200, 'detect: %s' % code)
    FRONT, CAB = 'esp:%s:yeelock.front' % GWID, 'esp:%s:yeelock.cabinet' % GWID
    check(d.store.device(FRONT) and d.store.device(CAB), 'the two locks are devices')
    d.store.add_event('device', 'cabinet history', 'info', CAB)
    # (5.96.1) one more that no longer exists: deleted for good from the Detect window, which stays open
    rows = d.esp_rows()
    for x in rows:
        if x['id'] == GWID:
            x.setdefault('gone', {})['yeelock.oldshed'] = {'name': 'Old shed', 'type': 'lock', 'module': 'yeelock', 'at': 1}
    d._esp_put(rows)
    d.store.upsert_device({'id': 'esp:%s:yeelock.oldshed' % GWID, 'name': 'Old shed', 'source': 'esp', 'kind': 'Lock', 'exposes': {}})

    print('renamed on the gateway: the Front drawer is the Porch now (its uid), the cabinet went and a Shed came')
    fr = gw.entities[0]
    fr.update(id='yeelock.porch', name='Porch')
    gw.states['yeelock.porch'] = gw.states.pop('yeelock.front')
    cab = gw.entities[1]
    cab.update(id='yeelock.shed', name='Shed')
    gw.states['yeelock.shed'] = gw.states.pop('yeelock.cabinet')

    web = W / 'web'
    shutil.copytree(str(HERE / 'web'), str(web))
    t = (web / 'zigmon-api.php').read_text()
    t = t.replace("const ZIGMON_PORT  = 9849;", "const ZIGMON_PORT  = %d;" % API_PORT)
    t = t.replace("const ZIGMON_TOKEN = '/run/zigmon/api-token';", "const ZIGMON_TOKEN = '%s';" % (W / 'token'))
    (web / 'zigmon-api.php').write_text(t)
    (W / 'token').write_text(d.token)
    php = subprocess.Popen(['php', '-S', '127.0.0.1:%d' % PHP_PORT, '-t', str(web)], cwd=str(web),
                           stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, stdin=subprocess.DEVNULL,
                           env=dict(os.environ, PHP_CLI_SERVER_WORKERS='6'))
    until(lambda: socket.create_connection(('127.0.0.1', PHP_PORT), 0.2).close() or True, 10)
    node_path = subprocess.run(['npm', 'root', '-g'], capture_output=True, text=True).stdout.strip()
    if not node_path or not (Path(node_path) / 'playwright').exists():
        check(False, 'no playwright here')
    else:
        (W / 'page.js').write_text(JS)
        shots = os.environ.get('SHOTS') or ''
        if shots:
            Path(shots).mkdir(parents=True, exist_ok=True)
        cfg = {'base': 'http://127.0.0.1:%d' % PHP_PORT, 'gwid': GWID, 'shots': shots}
        got = subprocess.run(['node', str(W / 'page.js')], capture_output=True, text=True, timeout=600, cwd=str(W),
                             stdin=subprocess.DEVNULL, env=dict(os.environ, NODE_PATH=node_path, H_CFG=json.dumps(cfg)))
        try:
            res = json.loads((got.stdout.strip().splitlines() or ['{}'])[-1])
        except ValueError:
            res = {'bad': ['the page script: ' + (got.stdout + got.stderr)[-1500:]]}
        for b in res.get('bad') or []:
            check(False, 'page: ' + b)
        check(res.get('checked', 0) >= 10, 'the page checked %r' % res.get('checked'))
    print('after the page')
    check(d.esp_device_id(GWID, 'yeelock.porch') == FRONT, 'the renamed lock keeps its device')
    check(d.esp_device_id(GWID, 'yeelock.shed') == CAB, 'the re-attached one is the cabinet\'s device')
    d.store.flush(10)
    evs = [x[0] for x in d.store.db.execute('SELECT detail FROM events WHERE device=?', (CAB,)).fetchall()]
    check(any('cabinet history' in m for m in evs) and any('Medicine cabinet' in m and 'Shed' in m for m in evs),
          'its history and the re-attach said: %r' % evs[-2:])
    alive = sorted(r[0] for r in d.store.db.execute("SELECT id FROM devices WHERE id LIKE 'esp:%:yeelock.%' AND removed=0"))
    check(alive == sorted([FRONT, CAB]), 'two lock devices, no duplicate: %r' % alive)
finally:
    try:
        gw.close()
    except Exception:                                        # noqa: BLE001
        pass
    if php is not None:
        php.terminate()

if bad:
    print('\n%d FAILED' % len(bad))
    sys.exit(1)
print('\nall passed')
