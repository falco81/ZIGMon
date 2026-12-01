#!/usr/bin/env python3
"""BLE presence of phones (esp32/PROTOCOL.md 11.13), ZIGMon's dashboard: Settings → Presence → People, with a person who
carries a phone that two fake gateways (test/mockesp_fw130.py) both have as a tag by its key:

  * the person's chip says "Phone (BLE) · in range" while gateway B sees it - though their list names gateway A's
    entity - and its title says it is added on 2 gateways;
  * "+ BLE tag / phone" offers the phone with "(phone)" and says that one entry is enough and how a phone is added;
  * the card's note explains it; desktop and phone width: no page error, nothing wider than the window; screenshots.

    python3 test/esp32_ble_phones_people_ui.py < /dev/null
    SHOTS=/some/dir python3 test/esp32_ble_phones_people_ui.py < /dev/null     # keeps the screenshots

Ports 20966 (the API), 20967 / 20968 (two fake gateways), 20969 (php -S). Every name, address and key is made up.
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
W = Path(tempfile.mkdtemp(prefix='zigmon-blephones-ui-'))
API_PORT, A_PORT, B_PORT, PHP_PORT = 20966, 20967, 20968, 20969
FP = 'irk:c90f1d7b0315307e'
bad = []
PROCS = []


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
import mockesp_fw130                                        # noqa: E402

zigmon.log = lambda msg, level='info', *a, **k: None
zigmon.load_config()
(W / 'state').mkdir()
zigmon.CONFIG.update({
    'db_file': str(W / 'z.db'), 'api_port': API_PORT, 'api_host': '127.0.0.1', 'token_file': str(W / 'token'),
    'pin': '', 'sensors': [], 'plugs': [], 'mqtt_host': '', 'log_file': '', 'state_dir': str(W / 'state'),
    'debug': 0, 'blacklist': 0, 'public_view': False, 'deck_dir': str(W / 'nodeck'), 'heating_enforce': 'never',
    'esp_fw_dir': str(W / 'espfw'), 'login_tries': 50})
d = zigmon.Daemon()
d.notify = lambda *a, **k: None
d.ESP_WAIT_S = 1
d.ESP_BACKOFF_S = (0.2, 0.5)
d.ESP_CERT_BACKOFF_S = 0.5
d.ESP_HELLO_S = 2
A_ID, B_ID = 'a1b2c3d4e5f6', 'b6c5d4e3f2a1'


class PhoneGateway(mockesp_fw130.Gateway130):
    def __init__(self, port, **kw):
        mockesp_fw130.Gateway130.__init__(self, port, **kw)
        self.store_forward = False
        for e in self.entities:
            if e['id'] == 'blepresence.jan_phone':
                e['tag'] = FP


A = PhoneGateway(A_PORT, name='Hall gateway', gw_id=A_ID).start()
B = PhoneGateway(B_PORT, name='Kitchen gateway', gw_id=B_ID).start()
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
        with urllib.request.urlopen(req, timeout=60) as r:
            return r.status, json.loads(r.read() or b'{}')
    except urllib.error.HTTPError as e:
        return e.code, json.loads(e.read() or b'{}')


PAGE_JS = r'''
const { chromium } = require('playwright');
const fs = require('fs');
const cfg = JSON.parse(process.env.H_CFG);
const out = {bad: [], checked: 0};
const ok = (c, w) => { out.checked++; if (!c) out.bad.push(w); };
const wait = ms => new Promise(r => setTimeout(r, ms));
fs.mkdirSync(cfg.shots, {recursive: true});
(async () => {
  const b = await chromium.launch();
  for (const vw of [[1600, 1000, 'desktop'], [420, 900, 'phone']]) {
    const ctx = await b.newContext({viewport: {width: vw[0], height: vw[1]}});
    const p = await ctx.newPage();
    p.setDefaultTimeout(15000);
    const errors = [];
    p.on('pageerror', e => errors.push(String(e).slice(0, 200)));
    const W = vw[2] + ': ';
    await p.goto(cfg.base + '/');
    await p.evaluate(async () => fetch('?api=login', {method: 'POST', credentials: 'same-origin',
      headers: {'Content-Type': 'application/json'}, body: JSON.stringify({name: 'owner', password: 'owner pass 12'})}));
    await p.goto(cfg.base + '/#control');
    await p.reload();
    await wait(1500);
    await p.evaluate(() => { showTab('control'); showControlSection('presence'); });
    await p.waitForFunction(() => document.querySelectorAll('#people-list .macchip.mactag').length > 0, null, {timeout: 20000});
    await wait(800);
    const chip = await p.evaluate(() => { const c = document.querySelector('#people-list .macchip.mactag');
      return {name: c.querySelector('.macname').textContent, addr: c.querySelector('.macaddr').textContent, title: c.title || c.dataset.said || ''}; });
    ok(chip.name === "Jan's phone" && chip.addr === 'Phone (BLE) · in range', W + 'the chip: ' + JSON.stringify(chip));
    ok(/Added on 2 gateways: home while any of them sees it/.test(chip.title), W + 'its title: ' + chip.title);
    const st = await p.evaluate(() => ({ tag: (document.querySelector('#people-list .person-row:not(.person-head) .tag') || {}).textContent,
      note: Array.from(document.querySelectorAll('#people-card .note')).map(n => n.textContent).join(' '),
      over: document.documentElement.scrollWidth > innerWidth + 1 }));
    ok(st.tag === 'in', W + 'Jan is in: ' + st.tag);
    ok(/BLE tag \/ phone/.test(st.note) && /Add a phone/.test(st.note) && /any/.test(st.note), W + 'the note: ' + st.note.slice(0, 300));
    ok(!st.over, W + 'wider than the window');
    await p.evaluate(() => document.getElementById('people-card').scrollIntoView({block: 'start'}));
    await wait(300);
    await p.screenshot({path: cfg.shots + '/zigmon-people-' + vw[2] + '.png'});
    // a second person: the phone is Jan's (on either gateway), so nothing is offered
    await p.evaluate(() => document.getElementById('person-add').click());
    await wait(500);
    await p.evaluate(() => { const rows = document.querySelectorAll('#people-list .person-row:not(.person-head)');
      Array.from(rows[rows.length - 1].querySelectorAll('button')).find(x => /BLE tag \/ phone/.test(x.textContent)).click(); });
    await wait(500);
    const second = await p.evaluate(() => { const m = Array.from(document.querySelectorAll('.zmodal, .modal, [role=dialog]')).filter(x => x.offsetParent !== null).pop();
      return m ? Array.from(m.querySelectorAll('option')).map(o => o.textContent) : null; });
    ok(second && second.length && !second.some(o => /Jan's phone/.test(o)), W + 'the phone (on either gateway) is Jan\'s: not offered to another person: ' + JSON.stringify(second));
    await p.evaluate(() => { const m = Array.from(document.querySelectorAll('.zmodal, .modal, [role=dialog]')).filter(x => x.offsetParent !== null).pop();
      Array.from(m.querySelectorAll('button')).find(x => /Cancel/.test(x.textContent)).click(); });
    await wait(400);
    // Jan's chip off (not saved), then + BLE tag / phone: the phone offered once, on 2 gateways
    await p.evaluate(() => { const c = document.querySelector('#people-list .macchip.mactag'); c.querySelector('button').click(); });
    await wait(400);
    await p.evaluate(() => { const row = document.querySelectorAll('#people-list .person-row:not(.person-head)')[0];
      Array.from(row.querySelectorAll('button')).find(x => /BLE tag/.test(x.textContent)).click(); });
    await wait(600);
    const modal = await p.evaluate(() => { const m = Array.from(document.querySelectorAll('.zmodal, .modal, [role=dialog]')).filter(x => x.offsetParent !== null).pop();
      return m ? {text: m.textContent, opts: Array.from(m.querySelectorAll('option')).map(o => o.textContent)} : null; });
    ok(modal && /A BLE tag or phone for Jan/.test(modal.text) && /one of them is enough/.test(modal.text) && /Add a phone/.test(modal.text),
      W + 'the picker says how: ' + JSON.stringify(modal && modal.text.slice(0, 400)));
    ok(modal && modal.opts.filter(o => /Jan's phone/.test(o)).length === 1 && modal.opts.some(o => /^Jan's phone \(phone\) — 2 gateways \(in range now\)$/.test(o)),
      W + 'the phone offered once, on 2 gateways: ' + JSON.stringify(modal && modal.opts));
    await p.screenshot({path: cfg.shots + '/zigmon-people-picker-' + vw[2] + '.png'});
    ok(!errors.length, W + 'page errors: ' + errors.join(' | '));
    await ctx.close();
  }
  await b.close();
  console.log(JSON.stringify(out));
})().catch(e => { out.bad.push('crashed: ' + String(e).slice(0, 400)); console.log(JSON.stringify(out)); });
'''

try:
    d.account_add('owner', 'admin', 'owner pass 12', must_change=False, quiet=True)
    S = call('/api/auth/login', {'name': 'owner', 'password': 'owner pass 12'})[1].get('token') or ''
    for gw, gid in ((A, A_ID), (B, B_ID)):
        gw.new_code()
        code, out = call('/api/esp', {'action': 'pair', 'address': '127.0.0.1:%d' % gw.port, 'code': gw.code[0],
                                      'fingerprint': gw.fingerprint, 'confirmed': True}, S)
        check(code == 200, 'pairing %s: %s %r' % (gid, code, out))
        check(until(lambda: any(g['id'] == gid and g.get('online') for g in call('/api/esp', session=S)[1].get('gateways') or []), 10),
              '%s online' % gid)
        call('/api/esp', {'action': 'detect', 'id': gid}, S)
    d.save_people([{'name': 'Jan', 'macs': ['esp:%s:blepresence.jan_phone' % A_ID], 'grace_s': 0, 'notify': False}])
    A.seen(-95, here=False)
    B.seen(-62, here=True)
    check(until(lambda: d.presence_state()['people'][0]['home'] is True, 8), 'Jan home by gateway B')

    NOW = W / 'web'
    shutil.copytree(str(HERE / 'web'), str(NOW))
    text = (NOW / 'zigmon-api.php').read_text()
    text = text.replace("const ZIGMON_PORT  = 9849;", "const ZIGMON_PORT  = %d;" % API_PORT)
    text = text.replace("const ZIGMON_TOKEN = '/run/zigmon/api-token';", "const ZIGMON_TOKEN = '%s';" % (W / 'token'))
    (NOW / 'zigmon-api.php').write_text(text)
    (W / 'token').write_text(d.token)
    php = subprocess.Popen(['php', '-S', '127.0.0.1:%d' % PHP_PORT, '-t', str(NOW)], cwd=str(NOW),
                           stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, stdin=subprocess.DEVNULL,
                           env=dict(os.environ, PHP_CLI_SERVER_WORKERS='6'))
    PROCS.append(php)
    until(lambda: socket.create_connection(('127.0.0.1', PHP_PORT), 0.2).close() or True, 10)
    node_path = subprocess.run(['npm', 'root', '-g'], capture_output=True, text=True).stdout.strip()
    if not node_path or not (Path(node_path) / 'playwright').exists():
        check(False, 'no playwright here')
    else:
        (W / 'page.js').write_text(PAGE_JS)
        shots = os.environ.get('SHOTS') or str(W / 'shots')
        got = subprocess.run(['node', str(W / 'page.js')], capture_output=True, text=True, timeout=300, cwd=str(W),
                             stdin=subprocess.DEVNULL, env=dict(os.environ, NODE_PATH=node_path,
                                                                H_CFG=json.dumps({'base': 'http://127.0.0.1:%d' % PHP_PORT, 'shots': shots})))
        try:
            res = json.loads((got.stdout.strip().splitlines() or ['{}'])[-1])
        except ValueError:
            res = {'bad': ['the page script: ' + (got.stdout + got.stderr)[-2500:]]}
        for b_ in res.get('bad') or []:
            check(False, 'page: ' + b_)
        check(res.get('checked', 0) >= 16, 'the page checked too little: %r' % res.get('checked'))
        print('  %d page checks' % res.get('checked', 0))
finally:
    for p_ in PROCS:
        p_.terminate()
    for g in (A, B):
        try:
            g.stop()
        except Exception:                                   # noqa: BLE001
            pass
    api_stop = getattr(api, 'stop', None)
    if api_stop:
        api_stop()

print('FAILED: %d' % len(bad) if bad else 'all good')
os._exit(1 if bad else 0)
