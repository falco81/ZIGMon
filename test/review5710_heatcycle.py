#!/usr/bin/env python3
"""(5.71) A room's presets in turn: one button goes through the presets picked, in the order picked; after the
last one the first again, and from anything not among them the first. The action is cycle:<p1>.<p2>... and the
editors pick it as "presets in turn ..." with a list beside it: the loop in its order (up, down, out) and the
other presets as chips to add.

    python3 test/review5710_heatcycle.py < /dev/null

Every name here is made up.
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
import urllib.error
import urllib.request
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent
W = Path(tempfile.mkdtemp(prefix='zigmon-heatcycle-'))
API_PORT, PHP_PORT = 20742, 20743
PROCS = []
bad = []


def until(fn, secs=8.0, step=0.05):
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


def check(ok, what):
    print(('ok   ' if ok else 'FAIL ') + what)
    if not ok:
        bad.append(what)
    return ok


sys.argv = ['zigmon']
sys.path.insert(0, str(HERE))
import zigmon                                               # noqa: E402

zigmon.log = lambda *a, **k: None
zigmon.load_config()
(W / 'state').mkdir()
zigmon.CONFIG.update({
    'db_file': str(W / 'z.db'), 'api_port': API_PORT, 'api_host': '127.0.0.1', 'token_file': str(W / 'token'),
    'pin': '', 'sensors': [], 'plugs': [], 'mqtt_host': '', 'log_file': '', 'state_dir': str(W / 'state'),
    'blacklist': 0, 'public_view': False, 'deck_dir': str(W / 'nodeck'), 'webproxy': 0})

print('the action')
va = zigmon.valid_action
check(va('cycle:comfort.eco.night') == 'cycle:comfort.eco.night', 'kept as written')
check(va('cycle:Eco, NIGHT, eco, nonsense, max') == 'cycle:eco.night.max', 'each preset once, nothing unknown: %r'
      % va('cycle:Eco, NIGHT, eco, nonsense, max'))
check(va('cycle:') is None and va('cycle:warm.cold') is None, 'no preset in it: not an action')
check(va('cycle:plan.comfort.eco.night.max.off.manual') == 'cycle:plan.comfort.eco.night.max.off.manual',
      'all seven fit')
check(zigmon.action_words('cycle:comfort.eco') == 'in turn comfort → eco', zigmon.action_words('cycle:comfort.eco'))
check(va('set:next') == 'set:next' and va('toggle') == 'toggle', 'the old ones as they were')

print('a press is the next one')
d = zigmon.Daemon()
d.notify = lambda *a, **k: None
d.heating_apply = lambda *a, **k: None
d.store.set_meta('rooms', json.dumps([{'id': 'r-a', 'name': 'Pokoj'}]))
d._heat_state_cache = None
d.save_heating({'enabled': True, 'rooms': {'r-a': {'mode': 'plan', 'heated': True, 'control': True}}})


def mode():
    return d.heating_config()['rooms']['r-a']['mode']


seen = []
for _ in range(5):
    d.heat_target('room:r-a', 'cycle:night.comfort.eco', 'a test')
    seen.append(mode())
check(seen == ['night', 'comfort', 'eco', 'night', 'comfort'],
      'from plan (not in the loop) to the first, then in order and round again: %r' % seen)
d.heat_target('room:r-a', 'set:max', 'a test')
d.heat_target('room:r-a', 'cycle:eco.off', 'a test')
check(mode() == 'eco', 'from max (not in the loop) to the first: %r' % mode())
d.heat_target('room:r-a', 'cycle:eco.off', 'a test')
check(mode() == 'off', 'and on: %r' % mode())
d.heat_target('room:r-a', 'cycle:rubbish', 'a test')
check(mode() == 'off', 'a loop of nothing changes nothing: %r' % mode())
d.heat_target('room:r-a', 'set:next', 'a test')
check(mode() == 'plan', 'the old "next" still goes its own way (off -> plan): %r' % mode())

print('the page')
page = (HERE / 'web' / 'index.php').read_text()
m = re.search(r'^var HEAT_CYCLE = .*?^function isCycleDo\(v\).*?$\n^function heatCycleWords\(v\) \{.*?^\}', page,
              re.S | re.M)
if check(m, 'heatCycleWords is on the page'):
    js = m.group(0) + """
console.log(JSON.stringify([heatCycleWords('cycle:night.comfort.eco'), heatCycleWords('cycle:Eco, eco,x,max'),
                            isCycleDo('cycle:eco'), isCycleDo('set:eco'), isHeatRoom('heat:room:r-a'), isHeatRoom('heat:temp:r-a')]));
"""
    got = json.loads(subprocess.run(['node', '-e', js], capture_output=True, text=True, timeout=60).stdout)
    check(got == [['night', 'comfort', 'eco'], ['eco', 'max'], True, False, True, False], 'read as the daemon does: %r' % got)
check("if (isHeatRoom(target)) opts.push(['cycle:', '\\u21bb presets in turn \\u2026'])" in page,
      'a room offers "presets in turn ..." beside "set to ..."')
check("box.appendChild(heatCyclePicker(st, target, current, put))" in page, 'the list beside it')
check("el('div', 'hcy-sec', 'Add')" in page and "'Move ' + w + ' up'" in page and "'Take ' + w + ' out'" in page,
      'the loop with up, down and out, the others as chips to add')
check("if (ring.length <= 2)" in page, 'two at least: a loop of one would be "set to"')
check(page.count("!(isCycleDo(") == 3, 'moving a binding, a rule or a trigger to another room keeps its loop')
check("if (isCycleDo(a)) return '\\u21bb in turn '" in page, 'a list says it in words')

print('the picker in a browser')
api = zigmon.ApiServer(d)
api.start()
time.sleep(0.3)


def call(path, body=None):
    h = {'X-Zigmon-Token': d.token, 'Content-Type': 'application/json', 'X-Zigmon-Client': '192.168.40.10'}
    req = urllib.request.Request('http://127.0.0.1:%d%s' % (API_PORT, path), headers=h,
                                 data=None if body is None else json.dumps(body).encode(),
                                 method='GET' if body is None else 'POST')
    try:
        with urllib.request.urlopen(req, timeout=30) as r:
            return r.status, json.loads(r.read() or b'{}')
    except urllib.error.HTTPError as e:
        return e.code, json.loads(e.read() or b'{}')


try:
    d.account_add('owner', 'admin', 'owner pass 12', must_change=False, quiet=True)
    S = call('/api/auth/login', {'name': 'owner', 'password': 'owner pass 12'})[1].get('token') or ''
    d.heat_target('room:r-a', 'set:eco', 'a test')
    # the bindings card shows where there is a plug to bind
    d.store.set_meta('managed', json.dumps({'plugs': [{'name': 'Plug-Lamp', 'host': '127.0.0.1:9', 'switch_id': 0,
                                                       'kind': 'plug', 'enabled': True}], 'sensors': []}))
    d.reload_devices()
    d.store.upsert_device({'id': 'zigbee:Button-Topeni', 'name': 'Button-Topeni', 'source': 'zigbee',
                           'kind': 'EndDevice', 'exposes': {'action': {}}})
    d.names.update({'Button-Topeni': 'zigbee:Button-Topeni'})
    d.save_bindings([{'device': 'zigbee:Button-Topeni', 'action': 'single', 'plug': 'heat:room:r-a',
                      'do': 'cycle:comfort.eco.night', 'enabled': True}])
    check(d.bindings()[0]['do'] == 'cycle:comfort.eco.night', 'a binding saves it: %r' % d.bindings()[0].get('do'))
    shutil.copytree(HERE / 'web', W / 'web')
    api_php = (W / 'web' / 'zigmon-api.php').read_text()
    api_php = api_php.replace("const ZIGMON_PORT  = 9849;", "const ZIGMON_PORT  = %d;" % API_PORT)
    api_php = api_php.replace("const ZIGMON_TOKEN = '/run/zigmon/api-token';", "const ZIGMON_TOKEN = '%s';" % (W / 'token'))
    (W / 'web' / 'zigmon-api.php').write_text(api_php)
    (W / 'token').write_text(d.token)
    PROCS.append(subprocess.Popen(['php', '-S', '127.0.0.1:%d' % PHP_PORT, str(W / 'web' / 'index.php')],
                                  cwd=str(W / 'web'), stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
                                  stdin=subprocess.DEVNULL, env=dict(os.environ, PHP_CLI_SERVER_WORKERS='4')))
    until(lambda: socket.create_connection(('127.0.0.1', PHP_PORT), 0.2).close() or True)
    SHOTS = os.environ.get('SHOTS') or str(W / 'shots')
    os.makedirs(SHOTS, exist_ok=True)
    js = r"""
const { chromium } = require('playwright');
const PORT = %(port)d, SH = %(shots)s, S = %(s)s;
const pop = () => {
  const p = document.querySelector('.hcy-pop');
  if (!p) return null;
  const rc = p.getBoundingClientRect(), vw = document.documentElement.clientWidth, vh = window.innerHeight;
  return {rows: Array.from(p.querySelectorAll('.hcy-row')).map(r => r.querySelector('.hcy-num').textContent + ' ' + r.querySelector('.hcy-n').textContent
            + (r.querySelector('.hcy-tag') ? ':' + r.querySelector('.hcy-tag').textContent : '')),
          chips: Array.from(p.querySelectorAll('.hcy-chip')).map(c => c.textContent),
          hint: p.querySelector('.hcy-hint').textContent, count: p.querySelector('.boxdd-how').textContent,
          inside: rc.left >= 0 && rc.right <= vw && rc.top >= 0 && rc.bottom <= vh,
          focus: document.activeElement ? (document.activeElement.getAttribute('aria-label') || document.activeElement.textContent) : ''};
};
(async () => {
  const b = await chromium.launch();
  const out = {};
  for (const [label, vp] of [['desk', {width: 2000, height: 1100}], ['phone', {width: 400, height: 900}]]) {
    const ctx = await b.newContext({viewport: vp, deviceScaleFactor: 2});
    await ctx.addCookies([{name: 'zigmon_session', value: S, url: 'http://127.0.0.1:' + PORT + '/'}]);
    const errors = [], r = {};
    const p = await ctx.newPage();
    p.on('pageerror', e => errors.push(String(e)));
    await p.goto('http://127.0.0.1:' + PORT + '/#control/auto-groups');
    await p.waitForSelector('#bindings-list .boxdd-btn', {timeout: 40000}).catch(() => {});
    await p.waitForTimeout(600);
    r.doOpts = await p.evaluate(() => {
      const s = Array.from(document.querySelectorAll('#bindings-list select')).filter(x => Array.from(x.options).some(o => o.value === 'cycle:'))[0];
      return s ? {value: s.value, opts: Array.from(s.options).map(o => o.value + '=' + o.textContent)} : null;
    });
    const btn = await p.$('#bindings-list .boxdd-btn');
    if (btn) {
      r.btn = await btn.evaluate(e => e.textContent);
      r.btnH = await btn.evaluate(e => Math.round(e.getBoundingClientRect().height));
      const row = await btn.evaluateHandle(e => e.closest('.bind-row') || e.parentElement);
      await row.asElement().scrollIntoViewIfNeeded();
      await row.asElement().screenshot({path: SH + '/cycle-row-' + label + '.png'});
      await btn.click();
      await p.waitForSelector('.hcy-pop', {timeout: 3000}).catch(() => {});
      await p.waitForTimeout(250);
      r.open = await p.evaluate(pop);
      await p.screenshot({path: SH + '/cycle-open-' + label + '.png'});
      if (label === 'desk') {
        await p.click('.hcy-pop .hcy-chip:nth-of-type(3)');           // + off
        await p.waitForTimeout(100);
        r.added = await p.evaluate(pop);
        await p.click('.hcy-pop .hcy-row:nth-of-type(4) [aria-label="Move off up"]');
        await p.waitForTimeout(100);
        r.moved = await p.evaluate(pop);
        await p.click('.hcy-pop .hcy-row:nth-of-type(1) [aria-label="Take comfort out"]');
        await p.click('.hcy-pop .hcy-row:nth-of-type(1) [aria-label="Take eco out"]');
        await p.waitForTimeout(100);
        r.two = await p.evaluate(pop);
        await p.click('.hcy-pop .hcy-row:nth-of-type(1) .hcy-x');          // two at least: stays
        await p.waitForTimeout(100);
        r.stays = await p.evaluate(pop);
        r.btnAfter = await p.evaluate(() => document.querySelector('#bindings-list .boxdd-btn').textContent);
        await p.screenshot({path: SH + '/cycle-edited-' + label + '.png'});
        await p.keyboard.press('Escape');
        await p.waitForTimeout(150);
        r.closed = await p.evaluate(() => !document.querySelector('.hcy-pop'));
        await p.click('#binding-save');
        await p.waitForTimeout(1500);
      } else await p.keyboard.press('Escape');
    } else await p.screenshot({path: SH + '/cycle-missing-' + label + '.png'});
    r.errors = errors;
    out[label] = r;
    await ctx.close();
  }
  console.log(JSON.stringify(out));
  await b.close();
})().catch(e => { console.log(JSON.stringify({fatal: String(e)})); process.exit(0); });
""" % {'port': PHP_PORT, 'shots': json.dumps(SHOTS), 's': json.dumps(S)}
    (W / 'run.js').write_text(js)
    node_path = subprocess.run(['npm', 'root', '-g'], capture_output=True, text=True).stdout.strip()
    try:
        res = subprocess.run(['node', str(W / 'run.js')], capture_output=True, text=True, timeout=300, cwd=str(W),
                             env=dict(os.environ, NODE_PATH=node_path))
        got = json.loads((res.stdout.strip().splitlines() or ['{}'])[-1])
    except Exception as e:                                       # noqa: BLE001
        got = {'fatal': repr(e)}
    check('fatal' not in got, 'the browser: %r' % got.get('fatal'))
    for label in ('desk', 'phone'):
        r = got.get(label) or {}
        o = r.get('doOpts') or {}
        check(o.get('value') == 'cycle:' and 'set:=set to …' in (o.get('opts') or [])
              and 'cycle:=↻ presets in turn …' in (o.get('opts') or []),
              '%s: Do is "presets in turn ...", beside "set to ...": %r' % (label, o))
        # the phone opens the page after the desk saved its edit
        want = {'desk': ('comfort \u2192 eco \u2192 night3', ['1 comfort', '2 eco:now', '3 night:next'], ['+plan', '+max', '+off', '+manual'], '3'),
                'phone': ('off \u2192 night2', ['1 off:next', '2 night'], ['+plan', '+comfort', '+eco', '+max', '+manual'], '2')}[label]
        check(r.get('btn') == want[0], '%s: the loop in the button: %r' % (label, r.get('btn')))
        check(32 <= (r.get('btnH') or 0) <= 36, '%s: one line high: %r' % (label, r.get('btnH')))
        op = r.get('open') or {}
        check(op.get('rows') == want[1], '%s: in order, where it is and where next (eco now; not in the loop: the first): %r'
              % (label, op.get('rows')))
        check(op.get('chips') == want[2], '%s: the others to add: %r' % (label, op.get('chips')))
        check(op.get('inside') and op.get('count') == want[3] + ' of 7 presets', '%s: inside the window: %r' % (label, op))
        check(not r.get('errors'), '%s: page errors: %r' % (label, r.get('errors')))
    dk = got.get('desk') or {}
    check((dk.get('added') or {}).get('rows', [])[-1:] == ['4 off'], 'a chip adds at the end: %r' % (dk.get('added') or {}).get('rows'))
    check((dk.get('moved') or {}).get('rows') == ['1 comfort', '2 eco:now', '3 off:next', '4 night'],
          'up moves it one place: %r' % (dk.get('moved') or {}).get('rows'))
    check((dk.get('moved') or {}).get('focus') == 'Move off up', 'and the key stays on it: %r' % (dk.get('moved') or {}).get('focus'))
    check((dk.get('two') or {}).get('rows') == ['1 off:next', '2 night'] and (dk.get('stays') or {}).get('rows') == ['1 off:next', '2 night'],
          'out with two, and the last two stay: %r' % dk.get('stays'))
    check(dk.get('btnAfter') == 'off → night2' and dk.get('closed'), 'the button follows: %r' % dk.get('btnAfter'))
    check(until(lambda: d.bindings()[0]['do'] == 'cycle:off.night', 5), 'saved: %r' % d.bindings()[0].get('do'))
finally:
    for pr in PROCS:
        pr.terminate()
    api.stop() if hasattr(api, 'stop') else None

if bad:
    print('\n%d FAILED' % len(bad))
    sys.exit(1)
print('\nall passed')
