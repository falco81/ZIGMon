"""(5.68) The desktop app's Energy and prices window - the topic "energy".

  * what the metered sockets and lights used: today, yesterday, this month and last, this year and last - in kWh and,
    with a price set, money; each one's share of the month; thirty days and twelve months back; a typical day;
  * where it is heading: today's end from the last seven days, the month's end from its pace, the year's;
  * spot prices on: now, today's and tomorrow's slots, today's low, high and average, and the cheapest 1, 2 and 3
    hours still to come - contiguous, never in the past;
  * only a key with the topic windows; through the relay too; names only (no address, no device id);
  * worked out at most once a minute (the power now is live).

    python3 test/review5680_energy.py < /dev/null

Ports 20580-20581. Every name here is made up.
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
W = Path(tempfile.mkdtemp(prefix='zigmon-energy-'))
API_PORT, PHP_PORT = 20580, 20581
bad = []
PROCS = []


def check(ok, what):
    if not ok:
        bad.append(what)
        print('  FAILED: ' + what)
    return ok


sys.argv = ['zigmon']
sys.path.insert(0, str(HERE))
import zigmon                                               # noqa: E402

zigmon.log = lambda *a, **k: None
zigmon.load_config()
(W / 'state').mkdir()
zigmon.CONFIG.update({
    'db_file': str(W / 'z.db'), 'api_port': API_PORT, 'api_host': '127.0.0.1', 'token_file': str(W / 'token'),
    'pin': '', 'sensors': [], 'mqtt_host': '', 'log_file': '', 'state_dir': str(W / 'state'), 'weather': False,
    'plugs': [{'name': 'Boiler', 'host': '127.0.0.1:9'}, {'name': 'Fridge', 'host': '127.0.0.1:9'},
              {'name': 'Desk lamp', 'host': '127.0.0.1:9', 'role': 'light'}],
    'price_per_kwh': 6.5, 'currency': 'Kč', 'standing_charge_month': 150,
    'debug': 0, 'blacklist': 0, 'public_view': False, 'deck_dir': str(W / 'nodeck'), 'webproxy': 0})
d = zigmon.Daemon()
d.notify = lambda *a, **k: None
api = zigmon.ApiServer(d)
api.start()
time.sleep(0.3)

# 400 days of each meter, hourly: the boiler 1 kWh an hour from 22 to 6, the fridge 40 Wh every hour, the lamp 10 Wh in
# the evening hours
NOW = time.time()
lt = time.localtime(NOW)
first = int(NOW // 3600 * 3600) - 400 * 86400
total = {'Boiler': 0.0, 'Fridge': 0.0, 'Desk lamp': 0.0}
ids = {p.name: p.device_id for p in d.plugs.values()}
rows = []
for t in range(first, int(NOW), 3600):
    h = time.localtime(t).tm_hour
    total['Boiler'] += 1000.0 if (h >= 22 or h < 6) else 0.0
    total['Fridge'] += 40.0
    total['Desk lamp'] += 10.0 if 18 <= h < 23 else 0.0
    for n, v in total.items():
        rows.append((t, ids[n], 'switch.aenergy.total', v))
        rows.append((t, ids[n], 'switch.apower', 1000.0 if n == 'Boiler' and (h >= 22 or h < 6) else 40.0 if n == 'Fridge' else 0.0))
with d.store.lock:
    d.store.db.executemany('INSERT OR REPLACE INTO samples(ts, device, key, value) VALUES (?, ?, ?, ?)', rows)
    d.store.db.commit()


def call(path, body=None, session=None, key=None):
    h = {'X-Zigmon-Token': d.token, 'Content-Type': 'application/json', 'X-Zigmon-Client': '192.168.40.10'}
    if session:
        h['X-Zigmon-Session'] = session
    if key is not None:
        h['X-Zigmon-Notifier'] = key
    if body is not None and session:
        body = dict(body, session=session)
    req = urllib.request.Request('http://127.0.0.1:%d%s' % (API_PORT, path), headers=h,
                                 data=None if body is None else json.dumps(body).encode(),
                                 method='GET' if body is None else 'POST')
    try:
        with urllib.request.urlopen(req, timeout=60) as r:
            return r.status, json.loads(r.read() or b'{}')
    except urllib.error.HTTPError as e:
        return e.code, json.loads(e.read() or b'{}')


try:
    d.account_add('owner', 'admin', 'owner pass 12', must_change=False, quiet=True)
    S = call('/api/auth/login', {'name': 'owner', 'password': 'owner pass 12'})[1].get('token') or ''
    call('/api/notifier/keys', {'action': 'enable'}, session=S)
    KEY = call('/api/notifier/keys', {'action': 'create', 'name': 'Office PC', 'devices': []}, session=S)[1].get('key')
    KEY2 = call('/api/notifier/keys', {'action': 'create', 'name': 'Kitchen', 'devices': [],
                                        'topics': {'view': True}}, session=S)[1].get('key')

    print('only a key with the topic windows')
    code, out = call('/api/notifier/topic/energy', key=KEY)
    check(code == 403, 'without topics.view: %s' % code)
    code, out = call('/api/notifier/hello', key=KEY2)
    check('energy' in (out.get('controls') or {}).get('topics', []), 'hello names the window: %r' % out.get('controls'))
    a = time.time()
    code, E = call('/api/notifier/topic/energy', key=KEY2)
    took = time.time() - a
    check(code == 200 and E.get('topic') == 'energy', 'the topic: %s %r' % (code, str(E)[:200]))
    print('      put together in %.0f ms' % (took * 1000))

    print('what was used, and what it cost')
    P = E.get('periods') or {}
    hours_today = lt.tm_hour + 1
    check(P.get('yesterday', {}).get('kwh') and abs(P['yesterday']['kwh'] - (8 * 1.0 + 24 * 0.04 + 5 * 0.01)) < 0.2,
          'yesterday: %r' % P.get('yesterday'))
    check(abs(P['yesterday']['cost'] - P['yesterday']['kwh'] * 6.5) < 0.05, 'its cost at the price: %r' % P['yesterday'])
    check(all(P.get(k, {}).get('kwh', 0) > 0 for k in ('today', 'month', 'year', 'last_year')), 'every period: %r' % P)
    check(P['last_month']['kwh'] > 200, 'last month: %r' % P['last_month'])
    check(E.get('currency') == 'Kč' and E.get('price_per_kwh') == 6.5 and E.get('standing') == 150, 'the price: %r'
          % {k: E.get(k) for k in ('currency', 'price_per_kwh', 'standing')})

    print('each one, its share')
    D = E.get('devices') or []
    check([x['name'] for x in D] == ['Boiler', 'Fridge', 'Desk lamp'], 'the order: %r' % [x['name'] for x in D])
    check(abs(sum(x['share'] for x in D) - 100) < 0.5 and D[0]['share'] > 80, 'the shares: %r' % [x['share'] for x in D])
    check(D[2]['kind'] == 'light' and D[0]['kind'] == 'socket', 'the kinds')
    check(not re.search(r'plug:|127\.0\.0\.1', json.dumps(E)), 'no address or device id')

    print('thirty days and twelve months back, a typical day')
    check(len(E.get('days') or []) == 30 and len(E.get('months') or []) == 12, 'the lengths')
    full = [x['kwh'] for x in E['days'][:-1]]
    check(all(abs(v - 9.01) < 0.3 for v in full[1:]), 'each full day ~9 kWh: %r' % full[:5])
    check(E['days'][-1]['ts'] < NOW <= E['days'][-1]['ts'] + 90000, 'the last is today')
    check(all(x['kwh'] > 200 for x in E['months'][:-1]), 'each month: %r' % [x['kwh'] for x in E['months']])
    T = E.get('typical') or []
    check(len(T) == 24 and T[23] is not None and T[23] > 900 and T[12] is not None and T[12] < 100,
          'the typical day: %r' % T)

    print('where it is heading')
    F = E.get('forecast') or {}
    check(abs(F.get('a_day_kwh', 0) - 9.01) < 0.3, 'a day: %r' % F.get('a_day_kwh'))
    check(F['today_kwh'] >= P['today']['kwh'] and F['today_kwh'] <= P['today']['kwh'] + 9.5, 'today: %r' % F)
    check(F['month_kwh'] >= P['month']['kwh'] and F['month_cost'] >= round(F['month_kwh'] * 6.5, 2), 'the month: %r' % F)
    check(F['year_kwh'] >= P['year']['kwh'] and F['year_cost'] is not None, 'the year: %r' % F)

    print('spot prices: the cheapest hours still to come')
    zigmon.CONFIG['_x'] = 1
    base = int(NOW // 900 * 900) - 4 * 3600

    def fake_spot(now=None):
        sl = []
        for i in range(96):
            st = base + i * 900
            pr = 3.0 if 8 <= (i // 4) <= 9 else 5.0
            if i in (60, 61, 62, 63):
                pr = 1.0              # the cheapest hour, 11 to 12 hours after base
            if i in (10, 11, 12, 13):
                pr = 0.5              # cheaper still, but already over
            sl.append({'start': st, 'end': st + 900, 'price': pr})
        return {'enabled': True, 'now': {'price': 5.0, 'end': int(NOW // 900 * 900 + 900)}, 'today': sl[:48],
                'tomorrow': sl[48:], 'unit': 'CZK/kWh', 'cheap': {}}
    d.spot_enabled = lambda: True
    d.spot_state = fake_spot
    d._ntf_energy_kept = None
    d.__dict__.get('_ntf_topic_kept', {}).pop('energy', None)
    code, E = call('/api/notifier/topic/energy', key=KEY2)
    SP = E.get('spot') or {}
    check(SP.get('now') == 5.0 and len(SP.get('today') or []) == 48 and len(SP.get('tomorrow') or []) == 48, 'the slots')
    C = {c['hours']: c for c in SP.get('cheapest') or []}
    check(C.get(1, {}).get('price') == 1.0 and C[1]['start'] == base + 60 * 900 and C[1]['end'] - C[1]['start'] == 3600,
          'the cheapest hour ahead, not one gone: %r' % C.get(1))
    check(C.get(2) and C[2]['end'] - C[2]['start'] == 7200 and C[2]['start'] >= NOW - 900, 'two hours: %r' % C.get(2))
    check(SP.get('low') == 0.5 and SP.get('high') == 5.0, 'today\'s low and high: %r' % {k: SP.get(k) for k in ('low', 'high')})

    print('at most once a minute; the power now is live')
    a = time.time()
    for _ in range(20):
        call('/api/notifier/topic/energy', key=KEY2)
    check(time.time() - a < 3, 'twenty asks: %.1f s' % (time.time() - a))

    print('through the relay')
    shutil.copytree(HERE / 'web', W / 'web')
    api_php = (W / 'web' / 'zigmon-api.php').read_text()
    api_php = api_php.replace("const ZIGMON_PORT  = 9849;", "const ZIGMON_PORT  = %d;" % API_PORT)
    api_php = api_php.replace("const ZIGMON_TOKEN = '/run/zigmon/api-token';", "const ZIGMON_TOKEN = '%s';" % (W / 'token'))
    (W / 'web' / 'zigmon-api.php').write_text(api_php)
    (W / 'token').write_text(d.token)
    php = subprocess.Popen(['php', '-S', '127.0.0.1:%d' % PHP_PORT, str(W / 'web' / 'index.php')], cwd=str(W / 'web'),
                           stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, stdin=subprocess.DEVNULL)
    PROCS.append(php)
    for _ in range(50):
        try:
            socket.create_connection(('127.0.0.1', PHP_PORT), 0.2).close()
            break
        except OSError:
            time.sleep(0.1)
    req = urllib.request.Request('http://127.0.0.1:%d/index.php?api=notifier&do=topic&name=energy' % PHP_PORT,
                                 headers={'X-Zigmon-Notifier': KEY2})
    with urllib.request.urlopen(req, timeout=30) as r:
        R = json.loads(r.read())
    check(R.get('topic') == 'energy' and len(R.get('days') or []) == 30, 'by the relay: %r' % str(R)[:200])
finally:
    for p_ in PROCS:
        p_.terminate()
    shutil.rmtree(W, ignore_errors=True)

print()
print('review5680_energy: %s' % ('all passed' if not bad else '%d failed' % len(bad)))
os._exit(1 if bad else 0)
