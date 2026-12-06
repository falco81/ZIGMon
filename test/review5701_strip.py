#!/usr/bin/env python3
"""(5.70.1) A Shelly strip as one thing to switch - and its sockets picked from a drop-down by their names.

5.70.0 put the strip's actions (every socket, the picked ones) on each of its sockets, and the picked ones were
a row of chips. Now:

  * strip:<a socket of it> is a target of its own: valid for a box of two or more switched here (never a plug
    of its own, never one watched only), called by what its sockets' names share ("the strip PlugX4-TVLoznice");
  * fired: on / off / toggle mean every socket (one Switch.SetMany), box:<what>:<relays> the picked ones;
    "on for ten minutes" is every socket on and every one off after; a socket is told what it always was;
  * a press taking it over holds each socket it switched; a link asking it says how many are on;
  * what 5.70.0 saved (a socket told box:...) is moved to the strip, once, and nothing else is touched;
  * renamed, the socket a strip is named by takes the strip with it;
  * the page (Playwright, desktop and phone): the strip is offered under "Socket strips", just above the
    sockets, only where its firmware takes the sockets in one request; its sockets offer none of the strip's
    actions; the picked ones are one line ("AppleTV, Switch, SamsungTV 3/4") opening a list with a tick for
    each by name and how each stands; a click changes what is saved, the last one cannot be taken out,
    Escape closes it; nothing sticks out, no page errors, no symbol a Windows menu cannot draw.

    python3 test/review5701_strip.py < /dev/null

Ports 20710-20715. Every name and address here is made up.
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
W = Path(tempfile.mkdtemp(prefix='zigmon-strip-'))
API_PORT, PHP_PORT, NEW_PORT, OLD_PORT, ONE_PORT, FAIL_PORT = 20710, 20711, 20712, 20713, 20714, 20715
PROCS = []
bad = []


def check(ok, what):
    print(('ok   ' if ok else 'FAIL ') + what)
    if not ok:
        bad.append(what)
    return ok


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


sys.argv = ['zigmon']
sys.path.insert(0, str(HERE))
import zigmon                                               # noqa: E402

print('the words')
sd = zigmon.strip_do
check(sd('on') == 'box:on' and sd('OFF') == 'box:off' and sd('toggle') == 'box:toggle', 'on / off / toggle: every socket')
check(sd('box:on:1.3') == 'box:on:1.3' and sd('pulse') is None and sd('set:5') is None, 'the picked ones; nothing else')

LOG = []
zigmon.log = lambda msg, level='info', *a, **k: LOG.append('%s %s' % (level, msg))
zigmon.load_config()
(W / 'state').mkdir()
zigmon.CONFIG.update({
    'db_file': str(W / 'z.db'), 'api_port': API_PORT, 'api_host': '127.0.0.1', 'token_file': str(W / 'token'),
    'pin': '', 'sensors': [], 'plugs': [], 'mqtt_host': '', 'log_file': '', 'state_dir': str(W / 'state'),
    'debug': 1, 'blacklist': 0, 'public_view': False, 'deck_dir': str(W / 'nodeck'), 'webproxy': 0,
    'plug_command_gap': 0.0, 'plug_min_request_gap': 0.0, 'plug_timeout': 3.0})


def box(port, ver, setmany, fails=''):
    env = dict(os.environ, MOCKPLUG_VER=ver, MOCKPLUG_SETMANY='1' if setmany else '0', MOCKPLUG_FAIL_RELAYS=fails)
    PROCS.append(subprocess.Popen([sys.executable, str(HERE / 'test' / 'mockplug.py'), str(port), '', '4'],
                                  env=env, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL))


box(NEW_PORT, '2.2.1', True)
box(OLD_PORT, '1.7.1', False)
box(FAIL_PORT, '2.2.1', True)
PROCS.append(subprocess.Popen([sys.executable, str(HERE / 'test' / 'mockplug.py'), str(ONE_PORT), '', '1'],
                              stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL))
for port in (NEW_PORT, OLD_PORT, FAIL_PORT, ONE_PORT):
    until(lambda: socket.create_connection(('127.0.0.1', port), 0.2).close() or True)

NAMES = {NEW_PORT: ['PlugX4-TVLoznice-AppleTV', 'PlugX4-TVLoznice-PS5', 'PlugX4-TVLoznice-Switch',
                    'PlugX4-TVLoznice-SamsungTV'],
         OLD_PORT: ['Strip-Old-1', 'Strip-Old-2', 'Strip-Old-3', 'Strip-Old-4'],
         FAIL_PORT: ['PlugX4-Obyvak-1', 'PlugX4-Obyvak-2', 'PlugX4-Obyvak-3', 'PlugX4-Obyvak-4']}
PLUGS = []
for port, names in NAMES.items():
    for ch, name in enumerate(names):
        PLUGS.append({'name': name, 'host': '127.0.0.1:%d' % port, 'switch_id': ch, 'kind': 'plug',
                      'role': 'light' if name.endswith('SamsungTV') else 'plug', 'host_state': 'enabled',
                      'mqtt_name': 'box-%d' % port, 'enabled': True, 'monitor_only': name == 'PlugX4-Obyvak-4'})
PLUGS.append({'name': 'Plug-Alone', 'host': '127.0.0.1:%d' % ONE_PORT, 'switch_id': 0, 'kind': 'plug',
              'role': 'plug', 'host_state': 'enabled', 'mqtt_name': 'alone', 'enabled': True})

d = zigmon.Daemon()
d.notify = lambda *a, **k: None
d.store.set_meta('managed', json.dumps({'plugs': PLUGS, 'sensors': []}))
d.reload_devices()
P = d.plug_by_name
STRIP = 'strip:PlugX4-TVLoznice-AppleTV'


def calls(port):
    with urllib.request.urlopen('http://127.0.0.1:%d/calls' % port, timeout=5) as r:
        return [c for c in json.loads(r.read()) if c[0] in ('Switch.Set', 'Switch.SetMany', 'Switch.Toggle')]


def outputs(port):
    return [P(n).output for n in NAMES[port]]


for p in list(d.plugs.values()):
    d.poll_plug(p, force=True)
try:
    print('a strip as a target')
    vt = d._valid_target
    check(vt(STRIP) == STRIP and vt('strip:plugx4-tvloznice-ps5') == 'strip:PlugX4-TVLoznice-PS5',
          'a socket of a strip names it (its own spelling kept)')
    check(all(vt(x) is None for x in ('strip:Plug-Alone', 'strip:PlugX4-Obyvak-4', 'strip:Nobody', 'strip:')),
          'not a plug of its own, not one watched only, not one that is not there')
    check(vt('PlugX4-TVLoznice-PS5') == 'PlugX4-TVLoznice-PS5', 'a socket is still a socket')
    check(d.target_label(STRIP) == 'the strip PlugX4-TVLoznice' and d.target_label('strip:Strip-Old-2') == 'the strip Strip-Old'
          and d.target_label('strip:PlugX4-Obyvak-2') == 'the strip PlugX4-Obyvak',
          'called by what its sockets share: %r' % d.target_label(STRIP))
    check(d._binding_targets(STRIP) == [('strip', P('PlugX4-TVLoznice-AppleTV'))] and d._binding_targets('strip:Plug-Alone') == [],
          'resolved to the strip')
    b = d.plug_snapshot(P('PlugX4-TVLoznice-Switch'))['box']
    check(b['name'] == 'PlugX4-TVLoznice' and b['key'] == 'PlugX4-TVLoznice-AppleTV' and b['one_call'] is True,
          'the dashboard is told its name and the socket it is named by: %r' % {k: b[k] for k in ('name', 'key', 'one_call')})
    check(d.plug_snapshot(P('PlugX4-Obyvak-1'))['box']['key'] == 'PlugX4-Obyvak-1', 'the first switched socket names it')

    print('fired')
    seen = len(calls(NEW_PORT))
    d._fire_spec(STRIP, 'on', 'test')
    check(until(lambda: outputs(NEW_PORT) == [1, 1, 1, 1], 4), 'on: every socket on - %r' % outputs(NEW_PORT))
    check(calls(NEW_PORT)[seen:] == [['Switch.SetMany', {'ids': [0, 1, 2, 3], 'on': True}]], 'in one request: %r'
          % calls(NEW_PORT)[seen:])
    seen = len(calls(NEW_PORT))
    d._fire_spec(STRIP, 'box:off:1.3', 'test')
    check(until(lambda: outputs(NEW_PORT) == [1, 0, 1, 0], 4), 'the picked ones off: %r' % outputs(NEW_PORT))
    check(calls(NEW_PORT)[seen:] == [['Switch.SetMany', {'ids': [1, 3], 'on': False}]], 'one request: %r' % calls(NEW_PORT)[seen:])
    d._fire_spec(STRIP, 'toggle', 'test')
    check(until(lambda: outputs(NEW_PORT) == [0, 0, 0, 0], 4), 'toggle with some on: all off - %r' % outputs(NEW_PORT))
    seen = len(calls(NEW_PORT))
    d._fire_spec('PlugX4-TVLoznice-PS5', 'on', 'test')
    check(until(lambda: outputs(NEW_PORT) == [0, 1, 0, 0], 4)
          and [c[0] for c in calls(NEW_PORT)[seen:]] == ['Switch.Set'], 'a socket is told just as it always was')
    LOG.clear()
    d._fire_spec(STRIP, 'pulse', 'test')
    time.sleep(0.3)
    check(any('a strip takes on, off and on / off' in x for x in LOG) and outputs(NEW_PORT) == [0, 1, 0, 0],
          'a pulse is not for a strip, and it says so: %r' % LOG[-1:])
    d._fire_target(('strip', P('PlugX4-TVLoznice-AppleTV')), 'for:10m', 'test')
    check(until(lambda: outputs(NEW_PORT) == [1, 1, 1, 1], 4), 'on for ten minutes: all on - %r' % outputs(NEW_PORT))
    back = d._for_backs.get('strip:PlugX4-TVLoznice-AppleTV') or {}
    check(back.get('back') == 'off' and back.get('target', ('',))[0] == 'strip', 'and the way back written down: %r' % back)
    d._fire_target(back['target'], back['back'], back['origin'])
    check(until(lambda: outputs(NEW_PORT) == [0, 0, 0, 0], 4), 'which puts all of them off: %r' % outputs(NEW_PORT))
    d._for_backs.pop('strip:PlugX4-TVLoznice-AppleTV', None)
    d._fire_spec('strip:Strip-Old-2', 'on', 'test')
    check(until(lambda: outputs(OLD_PORT) == [1, 1, 1, 1], 6), 'a strip on older firmware: one by one, all on')

    print('taken over, asked')
    d._fire_spec(STRIP, 'box:on:0.1', 'test')
    until(lambda: outputs(NEW_PORT) == [1, 1, 0, 0], 4)
    d._settle_member(('strip', P('PlugX4-TVLoznice-AppleTV')), 'box:on:0.1', 'a test button')
    check(bool(d.target_held('PlugX4-TVLoznice-AppleTV')) and bool(d.target_held('PlugX4-TVLoznice-PS5'))
          and not d.target_held('PlugX4-TVLoznice-Switch'), 'each socket it switched on is held')
    d._settle_member(('strip', P('PlugX4-TVLoznice-AppleTV')), 'for:2m', 'a test button')
    held = d.target_held('PlugX4-TVLoznice-SamsungTV') or {}
    check(held and float(held.get('until') or 0) - time.time() < 200, 'on for two minutes: all held for those minutes: %r' % held)
    for n in NAMES[NEW_PORT]:
        d.release_target(n)
    check(d.tap_state(d._binding_targets(STRIP))[1] == '2 of 4 on', 'a link asks: %r' % (d.tap_state(d._binding_targets(STRIP)),))

    print('what 5.70.0 saved is moved to the strip, once')
    d.store.set_meta('rules', json.dumps([{'id': 'm1', 'plug': 'PlugX4-TVLoznice-PS5', 'do': 'box:on:1.3'},
                                          {'id': 'm2', 'plug': 'PlugX4-TVLoznice-PS5', 'do': 'on'},
                                          {'id': 'm3', 'plug': '*', 'do': 'off'}]))
    d.store.set_meta('bindings', json.dumps([{'plug': 'PlugX4-TVLoznice-AppleTV', 'do': 'box:off'}]))
    d.store.set_meta('scenes', json.dumps([{'id': 'x', 'actions': [{'target': 'PlugX4-TVLoznice-Switch', 'do': 'box:toggle'},
                                                                    {'target': 'Plug-Alone', 'do': 'on'}]}]))
    d.store.set_meta('sequences', json.dumps([{'id': 'q', 'steps': ['PlugX4-TVLoznice-AppleTV|box:on:0',
                                                                     'PlugX4-TVLoznice-AppleTV|off', 'scene:x']}]))
    d.store.set_meta('box_rows_migrated', '')
    d._box_rows_migrate()
    rules = d.store.meta_json('rules')
    check([r['plug'] for r in rules] == ['strip:PlugX4-TVLoznice-PS5', 'PlugX4-TVLoznice-PS5', '*'], 'rules: %r' % rules)
    check(d.store.meta_json('bindings')[0]['plug'] == 'strip:PlugX4-TVLoznice-AppleTV', 'a binding')
    check([a['target'] for a in d.store.meta_json('scenes')[0]['actions']] == ['strip:PlugX4-TVLoznice-Switch', 'Plug-Alone'],
          'a scene: %r' % d.store.meta_json('scenes'))
    check(d.store.meta_json('sequences')[0]['steps'] == ['strip:PlugX4-TVLoznice-AppleTV|box:on:0', 'PlugX4-TVLoznice-AppleTV|off',
                                                         'scene:x'], 'a sequence: %r' % d.store.meta_json('sequences'))
    d.store.set_meta('rules', json.dumps([{'id': 'm1', 'plug': 'PlugX4-TVLoznice-PS5', 'do': 'box:on'}]))
    d._box_rows_migrate()
    check(d.store.meta_json('rules')[0]['plug'] == 'PlugX4-TVLoznice-PS5', 'and only once')

    print('renamed')
    d.store.set_meta('rules', json.dumps([{'id': 'n1', 'plug': STRIP, 'do': 'box:on'},
                                          {'id': 'n2', 'plug': 'PlugX4-TVLoznice-AppleTV', 'do': 'on'}]))
    d.retarget('PlugX4-TVLoznice-AppleTV', 'PlugX4-TVLoznice-ATV')
    check([r['plug'] for r in d.store.meta_json('rules')] == ['strip:PlugX4-TVLoznice-ATV', 'PlugX4-TVLoznice-ATV'],
          'the strip follows the socket it is named by: %r' % d.store.meta_json('rules'))
    d.store.set_meta('rules', '[]')

    print('the page')
    api = zigmon.ApiServer(d)
    api.start()
    time.sleep(0.3)

    def call(path, body=None, session=None):
        h = {'X-Zigmon-Token': d.token, 'Content-Type': 'application/json', 'X-Zigmon-Client': '192.168.40.10'}
        if session:
            h['X-Zigmon-Session'] = session
            if body is not None:
                body = dict(body, session=session)
        req = urllib.request.Request('http://127.0.0.1:%d%s' % (API_PORT, path), headers=h,
                                     data=None if body is None else json.dumps(body).encode(),
                                     method='GET' if body is None else 'POST')
        try:
            with urllib.request.urlopen(req, timeout=30) as r:
                return r.status, json.loads(r.read() or b'{}')
        except urllib.error.HTTPError as e:
            return e.code, json.loads(e.read() or b'{}')

    d.account_add('owner', 'admin', 'owner pass 12', must_change=False, quiet=True)
    S = call('/api/auth/login', {'name': 'owner', 'password': 'owner pass 12'})[1].get('token') or ''
    d.save_scenes([{'id': 'sc1', 'name': 'TVLoznice-All-ON', 'enabled': True, 'actions': [
        {'target': STRIP, 'do': 'box:on:0.2.3'},
        {'target': STRIP, 'do': 'box:off'},
        {'target': 'Plug-Alone', 'do': 'on'},
        {'target': 'PlugX4-TVLoznice-PS5', 'do': 'on'}]}])
    d.store.upsert_device({'id': 'zigbee:PIR-Chodba', 'name': 'PIR-Chodba', 'source': 'zigbee', 'kind': 'EndDevice',
                           'exposes': {'occupancy': {}}})
    d.store.upsert_device({'id': 'zigbee:Button4X', 'name': 'Button4X', 'source': 'zigbee', 'kind': 'EndDevice',
                           'exposes': {'action': {}}})
    d.names.update({'PIR-Chodba': 'zigbee:PIR-Chodba', 'Button4X': 'zigbee:Button4X'})
    d.save_rules([{'id': 'r1', 'device': 'zigbee:PIR-Chodba', 'key': 'occupancy', 'op': '==', 'value': 1,
                   'plug': STRIP, 'do': 'box:toggle:1.3', 'enabled': True, 'cooldown_s': 0},
                  {'id': 'r2', 'device': 'zigbee:PIR-Chodba', 'key': 'occupancy', 'op': '==', 'value': 1,
                   'plug': 'Plug-Alone', 'do': 'on', 'enabled': True, 'cooldown_s': 0}])
    d.save_bindings([{'device': 'zigbee:Button4X', 'action': '1_single', 'plug': STRIP, 'do': 'box:off:0.1', 'enabled': True},
                     {'device': 'zigbee:Button4X', 'action': '2_single', 'plug': 'PlugX4-TVLoznice-PS5', 'do': 'on',
                      'enabled': True}])
    d.save_schedules([{'id': 's1', 'target': STRIP, 'at': '07:00', 'do': 'box:off:2.3', 'days': 'all', 'enabled': True}])
    d.save_sequences([{'id': 'q1', 'name': 'TV-Cycle', 'enabled': True, 'steps': [STRIP + '|box:on:0.1', STRIP + '|box:off']}])
    d.save_presence_triggers([{'id': 't1', 'who': 'anyone', 'event': 'last_left', 'plug': STRIP, 'do': 'box:off:3',
                               'enabled': True}])
    check(d.rules()[0]['plug'] == STRIP and len(d.rules()) == 2 and d.bindings()[0]['plug'] == STRIP and d.schedules()[0]['target'] == STRIP
          and d.sequences()[0]['steps'][0] == STRIP + '|box:on:0.1' and d.presence_triggers()[0]['plug'] == STRIP,
          'every editor saves a strip')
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
const look = (host) => {
  const root = document.querySelector(host);
  if (!root) return {missing: true};
  const vw = document.documentElement.clientWidth;
  const sels = Array.from(root.querySelectorAll('select'));
  const tsel = sels.filter(s => Array.from(s.options).some(o => o.value.indexOf('strip:') === 0))[0];
  const groups = tsel ? Array.from(tsel.querySelectorAll('optgroup')).map(g => g.label) : [];
  const strips = tsel ? Array.from(tsel.options).filter(o => o.value.indexOf('strip:') === 0).map(o => o.value + '=' + o.textContent) : [];
  const stripDo = sels.filter(s => Array.from(s.options).some(o => o.value === 'box:on:'))[0];
  const sockDo = sels.filter(s => Array.from(s.options).some(o => o.value === 'toggle') && Array.from(s.options).some(o => o.value === 'off'));
  return {groups: groups, strips: strips,
          stripOpts: stripDo ? Array.from(stripDo.options).map(o => o.value) : [],
          stripLabels: stripDo ? Array.from(stripDo.options).map(o => o.textContent) : [],
          sockBox: sockDo.map(s => Array.from(s.options).some(o => o.value.indexOf('box:') === 0)),
          dd: Array.from(root.querySelectorAll('.boxdd-btn')).map(b => b.querySelector('.boxdd-names').textContent + ' ' + b.querySelector('.boxdd-cnt').textContent),
          ddH: Array.from(root.querySelectorAll('.boxdd-btn')).map(b => Math.round(b.getBoundingClientRect().height)),
          power: Array.from(document.querySelectorAll('option')).filter(o => /[⏻⭘]/.test(o.textContent) && /switch|all|picked/.test(o.textContent)).length,
          narrow: sels.filter(s => s.offsetParent && !s.hidden && s.getBoundingClientRect().width < 60).map(s => s.value),
          overflow: Array.from(root.querySelectorAll('.boxdd, .boxdd *')).filter(e => e.getBoundingClientRect().right > vw + 1).length};
};
(async () => {
  const b = await chromium.launch();
  const out = {};
  for (const [label, vp] of [['desk', {width: 2000, height: 1100}], ['phone', {width: 400, height: 900}]]) {
    const ctx = await b.newContext({viewport: vp, deviceScaleFactor: 2});
    await ctx.addCookies([{name: 'zigmon_session', value: S, url: 'http://127.0.0.1:' + PORT + '/'}]);
    const errors = [], r = {};
    let p = null;
    for (const [key, sec, host] of [['auto-scenes', 'auto-scenes', '#scenes-list'], ['auto-rules', 'auto-rules', '#rules-list'],
                                    ['auto-groups', 'auto-groups', '#bindings-list'], ['sched', 'auto-scenes', '#schedules-list'],
                                    ['seq', 'auto-scenes', '#sequences-list'], ['ptrig', 'presence', '#ptrig-list']]) {
      if (p) await p.close();
      p = await ctx.newPage();
      p.on('pageerror', e => errors.push(String(e)));
      await p.goto('http://127.0.0.1:' + PORT + '/#control/' + sec);
      await p.waitForSelector(host + ' .boxdd-btn', {timeout: 40000}).catch(() => {});
      await p.waitForTimeout(600);
      r[key] = await p.evaluate(look, host);
      const first = await p.$(host + ' .boxdd-btn');
      if (first) {
        const row = await first.evaluateHandle(e => e.closest('.act, .rule-pack, .bind-row, .sched-row, .step, .ptrig-row, .scene') || e.parentElement);
        await row.asElement().scrollIntoViewIfNeeded();
        await row.asElement().screenshot({path: SH + '/strip-' + key + '-' + label + '.png'});
        await first.click();
        await p.waitForSelector('.boxdd-pop', {timeout: 3000}).catch(() => {});
        await p.waitForTimeout(250);
        r[key].pop = await p.evaluate(() => {
          const pop = document.querySelector('.boxdd-pop');
          if (!pop) return null;
          const rc = pop.getBoundingClientRect(), vw = document.documentElement.clientWidth, vh = window.innerHeight;
          return {rows: Array.from(pop.querySelectorAll('.boxdd-opt')).map(o => o.querySelector('.boxdd-n').textContent + (o.getAttribute('aria-checked') === 'true' ? '*' : '')
                    + (o.querySelector('.boxdd-st') ? ':' + o.querySelector('.boxdd-st').textContent : '')),
                  inside: rc.left >= 0 && rc.right <= vw && rc.top >= 0 && rc.bottom <= vh, how: pop.querySelector('.boxdd-how').textContent,
                  focus: document.activeElement && document.activeElement.classList.contains('boxdd-opt'),
                  tick: getComputedStyle(pop.querySelector('.boxdd-opt[aria-checked="true"] .boxdd-cb')).backgroundColor};
        });
        await p.screenshot({path: SH + '/strip-' + key + '-open-' + label + '.png'});
        if (label === 'phone' && key === 'auto-scenes') {
          await p.click('.boxdd-pop .boxdd-opt:nth-of-type(2)');        // PS5 in
          await p.waitForTimeout(150);
          r.afterAdd = await p.evaluate(() => document.querySelector('#scenes-list .boxdd-btn').textContent);
          await p.click('.boxdd-pop .boxdd-opt:nth-of-type(1)');        // AppleTV out
          await p.waitForTimeout(150);
          r.afterOut = await p.evaluate(() => document.querySelector('#scenes-list .boxdd-btn').textContent);
          await p.keyboard.press('Escape');
          await p.waitForTimeout(150);
          r.closed = await p.evaluate(() => !document.querySelector('.boxdd-pop'));
          await p.click('#scene-save');
          await p.waitForTimeout(1500);
        } else if (label === 'desk' && key === 'auto-rules') {
          // only PS5 and SamsungTV: out with one, then the last cannot go
          await p.click('.boxdd-pop .boxdd-opt:nth-of-type(2)');
          await p.click('.boxdd-pop .boxdd-opt:nth-of-type(4)');
          await p.waitForTimeout(150);
          r.lastStays = await p.evaluate(() => document.querySelector('#rules-list .boxdd-btn').textContent);
          await p.mouse.click(5, 5);
          await p.waitForTimeout(150);
          r.awayCloses = await p.evaluate(() => !document.querySelector('.boxdd-pop'));
        } else {
          await p.keyboard.press('Escape');
        }
      } else await p.screenshot({path: SH + '/strip-missing-' + key + '-' + label + '.png'});
    }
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
    TEN = ['box:on', 'box:off', 'box:toggle', 'box:on:', 'box:off:', 'box:toggle:', 'for:10m', 'for:30m', 'for:2h', 'off-for:30m']
    WANT = {'auto-scenes': ['AppleTV, Switch, SamsungTV 3/4'], 'auto-rules': ['PS5, SamsungTV 2/4'],
            'auto-groups': ['AppleTV, PS5 2/4'], 'sched': ['Switch, SamsungTV 2/4'], 'seq': ['AppleTV, PS5 2/4'],
            'ptrig': ['SamsungTV 1/4']}
    for label in ('desk', 'phone'):
        r = got.get(label) or {}
        for sec in ('auto-scenes', 'auto-rules', 'auto-groups'):
            o = r.get(sec) or {}
            st = [x.split('=')[0] for x in o.get('strips') or []]
            check(st == ['strip:PlugX4-Obyvak-1', STRIP], '%s %s: the strips on firmware 2.2, not the old one: %r'
                  % (label, sec, o.get('strips')))
            check(any(x.endswith('PlugX4-TVLoznice · whole strip, 4 sockets') for x in o.get('strips') or []),
                  '%s %s: called by its name, with its sockets counted' % (label, sec))
            g = o.get('groups') or []
            check('Socket strips' in g and 'Sockets' in g and g.index('Socket strips') == g.index('Sockets') - 1,
                  '%s %s: under a heading of their own, just above the sockets: %r' % (label, sec, g))
            check(o.get('stripOpts') == TEN, '%s %s: a strip\'s actions: %r' % (label, sec, o.get('stripOpts')))
            check(o.get('sockBox') and not any(o.get('sockBox')), '%s %s: a socket has none of them: %r' % (label, sec, o.get('sockBox')))
            check(o.get('power') == 0, '%s %s: no symbol a Windows menu draws as a box' % (label, sec))
        for key, want in WANT.items():
            o = r.get(key) or {}
            short = [w.split(', ')[0] + ' +%d ' % (w.count(', ')) + w.split(' ')[-1] if ', ' in w else w for w in want]
            tiny = ['%d picked %s' % (w.count(', ') + 1, w.split(' ')[-1]) if ', ' in w else w for w in want]
            check(o.get('dd') == want or (label == 'phone' and o.get('dd') in (short, tiny)),
                  '%s %s: the picked ones by name (on a phone the first and how many more): %r' % (label, key, o.get('dd')))
            check(o.get('overflow') == 0 or (key, label) == ('sched', 'phone'), '%s %s: nothing sticks out (%r)'
                  % (label, key, o.get('overflow')))
            check(all(32 <= h <= 36 for h in o.get('ddH') or [0]), '%s %s: one line high: %r' % (label, key, o.get('ddH')))
            check(label == 'phone' or o.get('narrow') == [], '%s %s: no list squeezed beside it: %r' % (label, key, o.get('narrow')))
            pop = o.get('pop') or {}
            check(pop.get('inside') and pop.get('focus') and pop.get('tick') == 'rgb(88, 166, 255)',
                  '%s %s: the list opens inside the window, the first socket focused, ticks filled: %r' % (label, key, pop))
        pop = (r.get('auto-scenes') or {}).get('pop') or {}
        check(pop.get('rows') == ['PlugX4-TVLoznice-AppleTV*:on', 'PlugX4-TVLoznice-PS5:on', 'PlugX4-TVLoznice-Switch*:off', 'PlugX4-TVLoznice-SamsungTV*:off'] and pop.get('how') == 'in one request',
              '%s: each by name, ticked, as it stands now: %r' % (label, pop))
        check(not r.get('errors'), '%s: page errors: %r' % (label, r.get('errors')))
    ph, dk = got.get('phone') or {}, got.get('desk') or {}
    check(ph.get('afterAdd') == 'all 4 sockets4/4' and ph.get('afterOut') in ('PS5, Switch, SamsungTV3/4', 'PS5 +23/4', '3 picked3/4')
          and ph.get('closed'),
          'a click adds, a click takes out, Escape closes: %r' % ([ph.get('afterAdd'), ph.get('afterOut'), ph.get('closed')],))
    check([a['do'] for a in d.scenes()[0]['actions']][:1] == ['box:on:1.2.3'], 'and it is what is saved: %r'
          % ([a['do'] for a in d.scenes()[0]['actions']],))
    check(dk.get('lastStays') == 'SamsungTV1/4' and dk.get('awayCloses'), 'the last one stays; a click away closes: %r'
          % ([dk.get('lastStays'), dk.get('awayCloses')],))
    print('  screenshots in ' + SHOTS)
finally:
    for pr in PROCS:
        pr.terminate()

if bad:
    print('\n%d FAILED' % len(bad))
    sys.exit(1)
print('\nall passed')
