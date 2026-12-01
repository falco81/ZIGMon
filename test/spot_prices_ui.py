#!/usr/bin/env python3
"""Settings - Automation - Spot prices on the page (Playwright), against a daemon whose fetch is a
fake serving synthetic, sample-shaped OTE and ČNB answers - nothing goes to the internet.

  * off (as it comes): the switch, the empty chart saying nothing is fetched, the empty list;
  * on, today's and tomorrow's prices: the price now in the section's title and in the tiles,
    the chart (bars, the hours, the average, NOW, the planned quarter-hours in green), its
    tooltip, the Tomorrow tab, the plugs with their plans ("Tonight 01:00-02:15 ... avg");
  * tomorrow not out yet; OTE not answering at all: the empty states say so;
  * an entry added and saved from the page; a viewer sees the sign-in, not the prices;
  * desktop and phone, no page error, nothing wider than the window.

    python3 test/spot_prices_ui.py < /dev/null
    H_SHOTS=/some/dir python3 test/spot_prices_ui.py < /dev/null     # keeps the screenshots

Ports 20712 (the API), 20713 (php -S). Every name is made up; every price is synthetic.
"""
import json
import math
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

os.environ['TZ'] = 'Europe/Prague'
time.tzset()
HERE = Path(__file__).resolve().parent.parent
W = Path(tempfile.mkdtemp(prefix='zigmon-spotui-'))
API_PORT, PHP_PORT = 20712, 20713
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

LOG = []
zigmon.log = lambda msg, level='info', *a, **k: LOG.append('%s %s' % (level, msg))
zigmon.load_config()
(W / 'state').mkdir()
zigmon.CONFIG.update({
    'db_file': str(W / 'z.db'), 'api_port': API_PORT, 'api_host': '127.0.0.1', 'token_file': str(W / 'token'),
    'pin': '', 'sensors': [], 'plugs': [], 'mqtt_host': '', 'log_file': '', 'state_dir': str(W / 'state'),
    'debug': 0, 'blacklist': 0, 'public_view': False, 'deck_dir': str(W / 'nodeck'), 'heating_enforce': 'never',
    'webproxy': 0})
Z = zigmon


def curve(day, n):
    """A made-up day: cheap at night, a morning peak, a sunny midday dip (negative for a while on a
    Sunday-like day), the evening peak; EUR/MWh."""
    out = []
    for i in range(n):
        h = i * 24.0 / n
        v = 95 + 55 * math.exp(-((h - 8) ** 2) / 3) + 85 * math.exp(-((h - 19) ** 2) / 4) \
            - 70 * math.exp(-((h - 13) ** 2) / 5) - 40 * math.exp(-((h - 3) ** 2) / 4)
        v += 6 * math.sin(i * 1.7) + (8 if day.endswith('1') else 0)
        out.append(round(v, 2))
    return out


def ote_doc(values):
    pts = [{'x': str(i + 1), 'y': v} for i, v in enumerate(values)]
    return json.dumps({'axis': {}, 'data': {'dataLine': [
        {'title': 'Množství (MWh)', 'point': [{'x': p['x'], 'y': 900.0} for p in pts]},
        {'title': 'Cena (EUR/MWh)', 'point': pts}]}, 'graph': {}}).encode()


SERVE = {'ote': {}, 'fail': False}


def fake_get(url, timeout=None):
    if SERVE['fail']:
        raise OSError('connection timed out')
    if 'ote-cr.cz' in url:
        day = url.rsplit('=', 1)[1]
        return SERVE['ote'].get(day) or json.dumps({'data': {'dataLine': []}}).encode()
    if 'cnb.cz' in url:
        return 'x #1\nzemě|měna|množství|kód|kurz\nEMU|euro|1|EUR|24,215\n'.encode()
    raise AssertionError(url)


Z.spot_http_get = fake_get
d = Z.Daemon()
d.notify = lambda *a, **k: None
d.store.set_meta('managed', json.dumps({'plugs': [
    {'name': 'Water heater', 'host': '10.0.0.21', 'switch_id': 0, 'kind': 'plug', 'host_state': 'enabled'},
    {'name': 'Car charger', 'host': '10.0.0.22', 'switch_id': 0, 'kind': 'plug', 'host_state': 'enabled'},
    {'name': 'Garden lamp', 'host': '10.0.0.23', 'switch_id': 0, 'kind': 'plug', 'host_state': 'enabled',
     'role': 'light'}], 'sensors': []}))
d.reload_devices()
FIRED = []
d._fire_target = lambda target, do, origin, *a, **k: FIRED.append((target, do))
api = Z.ApiServer(d)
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


php = None
node_path = subprocess.run(['npm', 'root', '-g'], capture_output=True, text=True).stdout.strip()
shots = os.environ.get('H_SHOTS', '')
if shots:
    Path(shots).mkdir(parents=True, exist_ok=True)


def page(stage, extra=None):
    cfg = {'base': 'http://127.0.0.1:%d' % PHP_PORT, 'stage': stage}
    cfg.update(extra or {})
    got = subprocess.run(['node', str(W / 'page.js')], capture_output=True, text=True, timeout=600, cwd=str(W),
                         stdin=subprocess.DEVNULL,
                         env=dict(os.environ, NODE_PATH=node_path, H_CFG=json.dumps(cfg), H_SHOTS=shots))
    try:
        res = json.loads((got.stdout.strip().splitlines() or ['{}'])[-1])
    except ValueError:
        res = {'bad': ['the page script: ' + (got.stdout + got.stderr)[-1500:]]}
    for b in res.get('bad') or []:
        check(False, '%s: %s' % (stage, b))
    for line in res.get('said') or []:
        print('  ' + line)
    return res


def reset_prices():
    d.store.set_meta('spot_prices', '{}')
    d.store.set_meta('spot_plans', '{}')
    d.__dict__.pop('_spot_cache', None)
    d._spot_try().clear()


try:
    d.account_add('owner', 'admin', 'owner pass 12', must_change=False, quiet=True)
    d.account_add('vera', 'viewer', 'vera pass 1234', must_change=False, quiet=True)
    web = W / 'web'
    shutil.copytree(str(HERE / 'web'), str(web))
    t = (web / 'zigmon-api.php').read_text()
    t = t.replace("const ZIGMON_PORT  = 9849;", "const ZIGMON_PORT  = %d;" % API_PORT)
    t = t.replace("const ZIGMON_TOKEN = '/run/zigmon/api-token';", "const ZIGMON_TOKEN = '%s';" % (W / 'token'))
    (web / 'zigmon-api.php').write_text(t)
    (W / 'token').write_text(d.token)
    php = subprocess.Popen(['php', '-S', '127.0.0.1:%d' % PHP_PORT, '-t', str(web)], cwd=str(web),
                           stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, stdin=subprocess.DEVNULL,
                           env=dict(os.environ, PHP_CLI_SERVER_WORKERS='16'))   # each stage's pages leave a 25 s wait behind
    until(lambda: socket.create_connection(('127.0.0.1', PHP_PORT), 0.2).close() or True, 10)
    if not node_path or not (Path(node_path) / 'playwright').exists():
        check(False, 'no playwright here')
        raise SystemExit
    (W / 'page.js').write_text((HERE / 'test' / 'spot_prices_ui.js').read_text())

    print('off, as it comes')
    page('off')
    check(not d.spot_enabled(), 'still off after the page looked')

    print('on: today\'s and tomorrow\'s prices, two plugs')
    now = time.time()
    today = Z.spot_day_of(now)
    tomorrow = Z.spot_day_add(today, 1)
    SERVE['ote'] = {today: ote_doc(curve(today, Z.spot_day_seconds(today) // 900)),
                    tomorrow: ote_doc(curve(tomorrow, Z.spot_day_seconds(tomorrow) // 900))}
    d.spot_save({'enabled': True, 'fees_kwh': 1.25, 'vat_pct': 21, 'entries': [
        {'target': 'Water heater', 'hours': 3, 'from': '22:00', 'to': '06:00'},
        {'target': 'Car charger', 'hours': 2.5, 'from': '00:00', 'to': '00:00', 'contiguous': True, 'cap': 6.5},
        {'target': 'Garden lamp', 'hours': 1, 'from': '18:00', 'to': '23:00', 'enabled': False}]})
    d.spot_fetch(today)
    d.spot_fetch(tomorrow)            # whatever the hour here: the page is what is looked at
    d.spot_tick()
    check(len(d.spot_view()['plans']) >= 2, 'planned: %r' % d.spot_view()['plans'])
    page('on', {'today': today, 'tomorrow': tomorrow})

    print('tomorrow not out yet')
    reset_prices()
    SERVE['ote'] = {today: SERVE['ote'][today]}
    d.spot_fetch(today)
    d.spot_fetch(tomorrow)            # not published: a try written down, the next one later
    d.spot_plan_all(time.time())
    page('pending')

    print('OTE not answering')
    reset_prices()
    SERVE['fail'] = True
    d.spot_fetch(today)
    page('error')
    SERVE['fail'] = False
finally:
    if php is not None:
        php.terminate()

print('FAILED: %d' % len(bad) if bad else 'all good')
sys.exit(1 if bad else 0)
