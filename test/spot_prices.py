#!/usr/bin/env python3
"""Spot electricity prices (OTE day-ahead market) and the cheap-hours plugs - no network: the
fetch (zigmon.spot_http_get) is a fake that serves made-up, sample-shaped answers.

  * OTE's chart data read: hourly (24, and 23 / 25 on the days the clocks change) and
    quarter-hourly (96, 92 / 100), a reference hourly line beside the quarter-hours passed over,
    numbers as text with a decimal comma, "not published yet", a count that fits no day;
  * ČNB's daily rates read, EUR/MWh -> CZK/kWh, the rate asked once a day and kept;
  * the fetch: today's at the start, tomorrow's from 13:00 with tries spaced out (5, 10, 20, 30
    min) and given up at 16:00; kept on disk, so a restart asks nothing again;
  * the planning: scattered and contiguous, a window over midnight, a price limit, the days of
    23 and 25 hours, missing prices -> the fixed start;
  * the switching: on at a run's start and off at its end, once each, also across a restart; a
    socket switched off by hand during a run stays off until the next run; two adjoining runs not
    switched off in between; a socket taken over by hand left alone (honour_hold);
  * off by default: no fetch at all, the beat does nothing; an administrator's only (GET and POST);
  * the beat's cost while off and while nothing is due.

    TZ is set to Europe/Prague here. python3 test/spot_prices.py < /dev/null

Port 20711 (the API). Every name is made up; every price is synthetic.
"""
import json
import os
import shutil
import sys
import tempfile
import time
import urllib.error
import urllib.request
from pathlib import Path

os.environ['TZ'] = 'Europe/Prague'
time.tzset()
HERE = Path(__file__).resolve().parent.parent
W = Path(tempfile.mkdtemp(prefix='zigmon-spot-'))
API_PORT = 20711
bad = []


def check(ok, what):
    if not ok:
        bad.append(what)
        print('  FAILED: ' + what)
    return ok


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
H = 3600


# ---- sample-shaped answers (synthetic) ------------------------------------------------------
def ote_doc(values, ref_hourly=None, as_text=False):
    """The shape of OTE's @@chart-data: a volume line and a price line (and, optionally, an hourly
    reference line beside quarter-hours)."""
    def pts(vals):
        return [{'x': str(i + 1), 'y': (('%.2f' % v).replace('.', ',') if as_text else v)} for i, v in enumerate(vals)]
    lines = [{'bold': False, 'colour': 'A04000', 'point': pts([1000 + i for i in range(len(values))]),
              'title': 'Množství (MWh)', 'type': '1', 'useTooltip': True, 'useY2': False},
             {'bold': False, 'colour': 'FF6600', 'point': pts(values), 'title': 'Cena (EUR/MWh)', 'type': '2',
              'useTooltip': True, 'useY2': True}]
    if ref_hourly is not None:
        lines.append({'point': pts(ref_hourly), 'title': 'Cena 60min ref. (EUR/MWh)', 'type': '2'})
    return json.dumps({'axis': {'x': {'legend': 'Perioda'}, 'y': {'legend': 'Množství (MWh)'},
                                'y2': {'legend': 'Cena (EUR/MWh)'}},
                       'data': {'dataLine': lines},
                       'graph': {'title': 'Výsledky denního trhu ČR'}}).encode('utf-8')


EMPTY_OTE = json.dumps({'axis': {}, 'data': {'dataLine': []}, 'graph': {}}).encode()


def cnb_text(rate, day='01.12.2026'):
    return ('%s #232\nzemě|měna|množství|kód|kurz\nAustrálie|dolar|1|AUD|13,612\n'
            'EMU|euro|1|EUR|%s\nJaponsko|jen|100|JPY|13,555\n' % (day, ('%.3f' % rate).replace('.', ','))).encode('utf-8')


SERVE = {'ote': {}, 'cnb': 25.0, 'fail': set()}
CALLS = []


def fake_get(url, timeout=None):
    CALLS.append(url)
    if 'ote-cr.cz' in url:
        if 'ote' in SERVE['fail']:
            raise OSError('connection refused')
        day = url.rsplit('=', 1)[1]
        return SERVE['ote'].get(day, EMPTY_OTE)
    if 'cnb.cz' in url:
        if 'cnb' in SERVE['fail']:
            raise OSError('connection refused')
        return cnb_text(SERVE['cnb'])
    raise AssertionError('asked an address nobody expected: %s' % url)


Z.spot_http_get = fake_get

# =============================================================================================
print('OTE: hourly and quarter-hourly, the days the clocks change')
check(Z.spot_day_seconds('2026-12-01') == 24 * H, 'a plain day')
check(Z.spot_day_seconds('2026-03-29') == 23 * H, 'the day the clocks go forward (2026-03-29)')
check(Z.spot_day_seconds('2026-10-25') == 25 * H, 'the day the clocks go back (2026-10-25)')
for day, hours in (('2026-12-01', 24), ('2026-03-29', 23), ('2026-10-25', 25)):
    got = Z.spot_parse_ote(ote_doc([50.0 + i for i in range(hours)]), day)
    check(got['period'] == 3600 and len(got['eur']) == hours and got['eur'][0] == 50.0, 'hourly %s: %r' % (day, got))
    got = Z.spot_parse_ote(ote_doc([60.0 + i / 4.0 for i in range(hours * 4)]), day)
    check(got['period'] == 900 and len(got['eur']) == hours * 4 and got['eur'][1] == 60.25, '15-min %s' % day)
q = [80.0 + i for i in range(96)]
got = Z.spot_parse_ote(ote_doc(q, ref_hourly=[1.0] * 24), '2026-12-01')
check(got['period'] == 900 and got['eur'][:2] == [80.0, 81.0], 'a reference hourly line beside the quarter-hours: %r' % got['eur'][:3])
got = Z.spot_parse_ote(ote_doc([12.5] * 96, as_text=True), '2026-12-01')
check(got['eur'][0] == 12.5, 'numbers as text with a decimal comma')
doc = json.loads(ote_doc([10.0] * 24))
doc['data']['dataLine'][1]['point'] = list(reversed(doc['data']['dataLine'][1]['point']))
doc['data']['dataLine'][1]['point'][0]['y'] = 99.0                   # x=24, given first
check(Z.spot_parse_ote(json.dumps(doc), '2026-12-01')['eur'][23] == 99.0, 'the points put in order by x')
for raw, kind in ((EMPTY_OTE, Z.SpotNotYet), (b'<html>maintenance</html>', ValueError),
                  (ote_doc([1.0] * 50), ValueError), (ote_doc([1.0] * 96), ValueError)):
    try:
        Z.spot_parse_ote(raw, '2026-03-29' if len(raw) > 2000 else '2026-12-01')
        check(False, 'read when it should not be: %r' % raw[:60])
    except kind:
        pass
    except Exception as e:                                 # noqa: BLE001
        check(False, 'the wrong refusal %r for %r' % (e, raw[:60]))

print('ČNB and the conversion')
check(Z.spot_parse_cnb(cnb_text(24.195)) == 24.195, 'the EUR line')
check(Z.spot_parse_cnb('x\nHongkong|dolar|1|HKD|2,9\n'.encode('cp1250') + 'EMU|euro|1|EUR|25,000\n'.encode('cp1250')) == 25.0,
      'an older answer in cp1250')
check(abs(Z.spot_czk_kwh(100.0, 25.0) - 2.5) < 1e-9, '100 EUR/MWh at 25 CZK = 2.5 CZK/kWh')
check(abs(Z.spot_final(2.5, 1.0, 21.0) - 4.235) < 1e-9, 'fees and VAT on top')
try:
    Z.spot_parse_cnb(b'no rates today')
    check(False, 'a page without EUR read')
except ValueError:
    pass

# =============================================================================================
print('planning')
DAY = '2026-12-01'
NEXT = '2026-12-02'


def slots_of(day, eur, period=900, rate=25.0):
    return Z.spot_slots({'period': period, 'eur': eur, 'rate': rate}, day)


def hhmm(ts):
    return time.strftime('%H:%M', time.localtime(ts))


def runs_words(plan):
    return ['%s-%s' % (hhmm(a), hhmm(b)) for a, b in plan['runs']]


# a valley at 03:00-04:00 and a lonely cheap quarter at 01:00
eur = [100.0] * 96
for i in range(12, 16):
    eur[i] = 20.0
eur[4] = 10.0
eur[40] = 30.0
sl = slots_of(DAY, eur)
ws, we = Z.spot_window(DAY, '00:00', '00:00')
p = Z.spot_plan(sl, ws, we, 1.25)
check(runs_words(p) == ['01:00-01:15', '03:00-04:00'], 'scattered: the five cheapest quarters: %r' % runs_words(p))
p = Z.spot_plan(sl, ws, we, 1.25, contiguous=True)
check(runs_words(p) == ['03:00-04:15'] or runs_words(p) == ['02:45-04:00'], 'contiguous: one block: %r' % runs_words(p))
check(len(p['runs']) == 1 and p['runs'][0][1] - p['runs'][0][0] == 5 * 900, 'contiguous: 1 h 15 min in one piece')
p = Z.spot_plan(sl, ws, we, 2, cap=0.6)                     # 20 EUR = 0.5 CZK; 30 EUR = 0.75
check(runs_words(p) == ['01:00-01:15', '03:00-04:00'] and 'under the price limit' in p['note'],
      'a price limit: only what is under it: %r %r' % (runs_words(p), p['note']))
p = Z.spot_plan(sl, ws, we, 2, contiguous=True, cap=0.6)
check(p['runs'] == [] and p['note'], 'contiguous with a limit no block meets: nothing: %r' % p)
check(abs(Z.spot_plan(sl, ws, we, 1)['avg'] - (0.25 + 3 * 0.5) / 4) < 1e-9, 'the average of what was chosen')
p = Z.spot_plan(sl, ws, we, 1, price=lambda v: Z.spot_final(v, 1.0, 21.0))
check(runs_words(p) == ['01:00-01:15', '03:00-03:45'], 'fees and VAT do not change the order: %r' % runs_words(p))
# over midnight: today's evening dear, tomorrow 02:00 cheap
eur2 = [100.0] * 96
eur2[8:12] = [5.0] * 4
sl2 = sl + slots_of(NEXT, eur2)
ws, we = Z.spot_window(DAY, '22:00', '06:00')
check(we - ws == 8 * H and hhmm(we) == '06:00', 'the window 22:00-06:00 ends the next morning')
p = Z.spot_plan(sl2, ws, we, 1)
check(runs_words(p) == ['02:00-03:00'] and Z.spot_day_of(p['runs'][0][0]) == NEXT, 'over midnight: %r' % runs_words(p))
check(Z.spot_plan(sl, ws, we, 1) is None, 'tomorrow missing: no plan (the fixed start then)')
fb = Z.spot_fallback(ws, we, 2)
check([[hhmm(a), hhmm(b)] for a, b in fb] == [['22:00', '00:00']], 'the fixed start: the window\'s: %r' % fb)
fb = Z.spot_fallback(ws, we, 2, '01:30')
check([[hhmm(a), hhmm(b)] for a, b in fb] == [['01:30', '03:30']] and Z.spot_day_of(fb[0][0]) == NEXT,
      'the fixed start at 01:30, the next morning: %r' % fb)
fb = Z.spot_fallback(ws, we, 3, '04:00')
check([[hhmm(a), hhmm(b)] for a, b in fb] == [['04:00', '06:00']], 'never past the window\'s end: %r' % fb)
# the days of 23 and 25 hours: whole-day windows
for day, hours in (('2026-03-29', 23), ('2026-10-25', 25)):
    e = [100.0] * (hours * 4)
    e[-1] = 1.0                                             # the day's last quarter is the cheapest
    e[9] = 2.0                                              # 02:15 in winter time; 03:15 summer time on the 29th
    s = slots_of(day, e)
    ws, we = Z.spot_window(day, '00:00', '00:00')
    check(we - ws == hours * H, '%s: the whole day is %d h' % (day, hours))
    p = Z.spot_plan(s, ws, we, 0.5)
    check(p and p['runs'][-1][1] == we and runs_words(p)[-1].startswith('23:45'),
          '%s: the last quarter is at 23:45 local: %r' % (day, p and runs_words(p)))
    first = p['runs'][0][0] - ws
    check(first == 9 * 900, '%s: the tenth quarter counted from midnight, not from the clock' % day)
    hourly = Z.spot_slots({'period': 3600, 'eur': [10.0] * hours, 'rate': 25.0}, day)
    check(len(hourly) == hours * 4 and Z.spot_plan(hourly, ws, we, hours) is not None,
          '%s: hourly prices fill every quarter-hour' % day)
# the fall-back night: 02:00-03:00 happens twice; a window 01:00-04:00 is four hours long
ws, we = Z.spot_window('2026-10-25', '01:00', '04:00')
check(we - ws == 4 * H, 'the night the clocks go back: 01:00-04:00 is 4 h')
ws, we = Z.spot_window('2026-03-29', '01:00', '04:00')
check(we - ws == 2 * H, 'the night the clocks go forward: 01:00-04:00 is 2 h')

# =============================================================================================
print('the daemon: off by default, the fetch, the cache')
d = Z.Daemon()
d.notify = lambda *a, **k: None
d.store.set_meta('managed', json.dumps({'plugs': [
    {'name': 'Boiler', 'host': '10.0.0.21', 'switch_id': 0, 'kind': 'plug', 'host_state': 'enabled'},
    {'name': 'Charger', 'host': '10.0.0.22', 'switch_id': 0, 'kind': 'plug', 'host_state': 'enabled'}],
    'sensors': []}))
d.reload_devices()
FIRED = []


def record_fire(target, do, origin, pulse_ms=None, facts=None, honour_hold=False, *a, **k):
    FIRED.append((target, do, honour_hold))


d._fire_target = record_fire
check(d.spot_enabled() is False, 'off by default')
for _ in range(100):
    d.spot_beat()
d.spot_tick(Z.spot_at(DAY, '13:30'), fetch_inline=True)
check(CALLS == [], 'off: nothing fetched: %r' % CALLS)
check(d.spot_state() == {'enabled': False}, 'off: the accessor says so')

# switched on at 10:00 on DAY: today's prices fetched at once, tomorrow not before 13:00
SERVE['ote'][DAY] = ote_doc(eur)
d.spot_save({'enabled': True, 'fees_kwh': 0, 'vat_pct': 0,
             'entries': [{'target': 'Boiler', 'hours': 1, 'from': '22:00', 'to': '06:00', 'contiguous': True}]})
check(d.spot_enabled(), 'switched on')
t = Z.spot_at(DAY, '10:00')
d.spot_tick(t, fetch_inline=True)
check(sum('ote-cr.cz' in c for c in CALLS) == 1 and sum('cnb.cz' in c for c in CALLS) == 1, 'today fetched, with the rate: %r' % CALLS)
check(any('report_date=%s' % DAY in c for c in CALLS) and any('date=01.12.2026' in c for c in CALLS), 'the addresses: %r' % CALLS)
check(abs(d.spot_price_at(Z.spot_at(DAY, '03:10'))['spot'] - 0.5) < 1e-9, 'the price at 03:10: 20 EUR = 0.5 CZK/kWh')
n0 = len(CALLS)
d.spot_tick(Z.spot_at(DAY, '12:59'), fetch_inline=True)
check(len(CALLS) == n0, 'tomorrow not asked before 13:00')
# 13:00: not published yet -> tries at +5, +10, +20, +30, +30... until 16:00
t = Z.spot_at(DAY, '13:00')
d.spot_tick(t, fetch_inline=True)
check(len(CALLS) == n0 + 1 and NEXT in CALLS[-1], 'tomorrow asked at 13:00: %r' % CALLS[n0:])
tries = [t]
while t < Z.spot_at(DAY, '16:30'):
    t += 60
    before = len(CALLS)
    d.spot_tick(t, fetch_inline=True)
    if len(CALLS) > before:
        tries.append(t)
gaps = [int((b - a) / 60) for a, b in zip(tries, tries[1:])]
check(gaps[:4] == [5, 10, 20, 30] and all(g == 30 for g in gaps[4:]), 'spaced out 5, 10, 20, 30, 30...: %r' % gaps)
check(max(tries) < Z.spot_at(DAY, '16:00'), 'nothing asked after 16:00: %s' % hhmm(max(tries)))
check(d._spot_try()[NEXT].get('gave_up'), 'given up for the day')
d.store.flush(10)
with d.store.lock:
    EV = [r[0] for r in d.store.db.execute('SELECT detail FROM events').fetchall()]
check(any('did not come by 16:00' in e for e in EV), 'said in the events: %r' % EV[-3:])
before = len(CALLS)
d.spot_tick(Z.spot_at(DAY, '20:00'), fetch_inline=True)
check(len(CALLS) == before, 'nothing in the evening after giving up')
# the fixed start: the window opens at 22:00 without tomorrow's prices
FIRED.clear()
d.spot_tick(Z.spot_at(DAY, '22:00'), fetch_inline=True)
plan = d._spot_meta('spot_plans').get('%s@%s' % (d.spot_config()['entries'][0]['id'], DAY))
check(plan and plan['basis'] == 'fallback' and [[hhmm(a), hhmm(b)] for a, b, *_ in plan['runs']] == [['22:00', '23:00']],
      'no prices: the fixed start at the window\'s start: %r' % plan)
check(FIRED == [('Boiler', 'on', True)], 'switched on at 22:00, honouring a hold: %r' % FIRED)
d.spot_tick(Z.spot_at(DAY, '23:00'), fetch_inline=True)
check(FIRED[-1] == ('Boiler', 'off', True), 'switched off at 23:00: %r' % FIRED)
# midnight: "tomorrow" is today and missing: asked at once, and the plan, already under way, stays
SERVE['ote'][NEXT] = ote_doc(eur2)
before = len(CALLS)
d.spot_tick(Z.spot_at(NEXT, '00:00') + 30, fetch_inline=True)
check(len(CALLS) > before and NEXT in CALLS[before], 'after midnight the day is asked again as today')
check(d._spot_meta('spot_plans')['%s@%s' % (d.spot_config()['entries'][0]['id'], DAY)]['basis'] == 'fallback',
      'a window under way keeps its plan')

print('kept across a restart')
SERVE['ote']['2026-12-03'] = ote_doc([40.0] * 96)
d.spot_tick(Z.spot_at(NEXT, '13:05'), fetch_inline=True)
check('2026-12-03' in d._spot_meta('spot_prices'), 'tomorrow fetched at 13:05')
cnb_calls = sum('cnb.cz' in c for c in CALLS)
check(cnb_calls == 2, 'the rate asked once a day (two days, two asks): %d' % cnb_calls)
d.store.flush(10)
d2 = Z.Daemon()
d2.notify = lambda *a, **k: None
d2._fire_target = record_fire
before = len(CALLS)
d2.spot_tick(Z.spot_at(NEXT, '13:30'), fetch_inline=True)
check(len(CALLS) == before, 'a restart asks nothing again: %r' % CALLS[before:])
check(d2.spot_enabled() and len(d2._spot_meta('spot_prices')) >= 2, 'the settings and prices kept')

# =============================================================================================
print('switching at the edges')
for x in (d, d2):
    x.store.set_meta('spot_plans', '{}')
    x.__dict__.pop('_spot_cache', None)
d = d2
FIRED.clear()
# 2026-12-03: a valley 01:00-02:00 and 03:00-03:30, scattered 1.5 h in 00:00-06:00
e3 = [100.0] * 96
for i in list(range(4, 8)) + [12, 13]:
    e3[i] = 10.0
SERVE['ote']['2026-12-03'] = ote_doc(e3)
prices = dict(d._spot_meta('spot_prices'))
prices.pop('2026-12-03', None)
d._spot_put('spot_prices', prices)
D3 = '2026-12-03'
d.spot_save({'entries': [{'target': 'Boiler', 'hours': 1.5, 'from': '00:00', 'to': '06:00'}]})
d.spot_tick(Z.spot_at(NEXT, '14:00'), fetch_inline=True)
eid = d.spot_config()['entries'][0]['id']
plan = d._spot_meta('spot_plans').get('%s@%s' % (eid, D3))
check(plan and plan['basis'] == 'prices' and [[hhmm(a), hhmm(b)] for a, b, *_ in plan['runs']] == [['01:00', '02:00'], ['03:00', '03:30']],
      'planned once the prices came: %r' % (plan and plan['runs']))
st = d.spot_state(Z.spot_at(NEXT, '14:00'))
check(st['enabled'] and st['tomorrow'] and len(st['tomorrow']) == 96 and st['cheap'].get(eid), 'the accessor: tomorrow, the cheap runs')
nxt = d.spot_next_due(Z.spot_at(NEXT, '14:00'))
check(nxt <= Z.spot_at(D3, '00:00') + 1, 'the next moment due is midnight at the latest: %s' % hhmm(nxt))
seq = []
t = Z.spot_at(D3, '00:00')
while t <= Z.spot_at(D3, '04:00'):
    before = len(FIRED)
    d.spot_tick(t, fetch_inline=True)
    for f in FIRED[before:]:
        seq.append((hhmm(t), f[1]))
    t += 60
check(seq == [('01:00', 'on'), ('02:00', 'off'), ('03:00', 'on'), ('03:30', 'off')], 'on and off at the edges: %r' % seq)

# a socket switched off by hand during a run stays off; the next run switches it on again
d.store.set_meta('spot_plans', '{}')
d.__dict__.pop('_spot_cache', None)
FIRED.clear()
D4 = '2026-12-04'
e4 = [100.0] * 96
for i in list(range(4, 8)) + list(range(16, 20)):
    e4[i] = 10.0                                            # 01:00-02:00 and 04:00-05:00
p4 = dict(d._spot_meta('spot_prices'))
p4[D4] = {'period': 900, 'eur': e4, 'rate': 25.0, 'rate_day': D3, 'at': 1}
d._spot_put('spot_prices', p4)
d.spot_save({'entries': [{'target': 'Boiler', 'hours': 2, 'from': '00:00', 'to': '06:00'}]})
del d._fire_target                                       # the real switching path again
boiler = d.plug_by_name('Boiler')
SWITCHED = []
d.set_plug_output = lambda p, on, origin, *a, **k: (SWITCHED.append((p.name, on, origin)), (True, 'ok'))[1]
d.mqtt_command = lambda *a, **k: True


def tick_at(day, hm, secs=0):
    d.spot_tick(Z.spot_at(day, hm) + secs, fetch_inline=True)
    time.sleep(0.15)                                        # the switch runs on a thread of its own


tick_at(D4, '00:30')
tick_at(D4, '01:00')
check([s[:2] for s in SWITCHED] == [('Boiler', True)], 'on at 01:00 through the switching path: %r' % SWITCHED)
SWITCHED.append(('Boiler', False, 'by hand'))               # somebody switches it off at the socket
for m in range(1, 60, 7):
    tick_at(D4, '01:%02d' % m)
check(SWITCHED[-1] == ('Boiler', False, 'by hand'), 'switched off by hand during a run: left off: %r' % SWITCHED[-2:])
tick_at(D4, '02:00')
check([s[:2] for s in SWITCHED[2:]] == [('Boiler', False)], 'off at the run\'s end (already off: harmless): %r' % SWITCHED)
tick_at(D4, '04:00')
check([s[:2] for s in SWITCHED[-1:]] == [('Boiler', True)], 'the next run switches it on again: %r' % SWITCHED[-1:])
# a hold (taken over by hand on a button) is honoured
d.hold_target('Boiler', 'a test', seconds=3600)
n = len(SWITCHED)
tick_at(D4, '05:00')
check(len(SWITCHED) == n, 'a socket taken over by hand is left alone: %r' % SWITCHED[n:])
d.release_target('Boiler')
# a restart in the middle of a run: not switched on a second time
d.store.set_meta('spot_plans', '{}')
d.__dict__.pop('_spot_cache', None)
SWITCHED.clear()
tick_at(D4, '04:10')
check([s[:2] for s in SWITCHED] == [('Boiler', True)], 'back in the middle of a run: switched on (caught up): %r' % SWITCHED)
d3 = Z.Daemon()
d3.notify = lambda *a, **k: None
d3.set_plug_output = d.set_plug_output
d3.mqtt_command = d.mqtt_command
d3.spot_tick(Z.spot_at(D4, '04:20'), fetch_inline=True)
time.sleep(0.15)
check(len(SWITCHED) == 1, 'a restart during the run switches nothing again: %r' % SWITCHED)
d3.spot_tick(Z.spot_at(D4, '05:00'), fetch_inline=True)
time.sleep(0.15)
check([s[:2] for s in SWITCHED[1:]] == [('Boiler', False)], 'and switches off at its end: %r' % SWITCHED)
d = d3
d._fire_target = record_fire
# two whole-day windows meeting at midnight with a run each side of it: no off in between
FIRED.clear()
d.store.set_meta('spot_plans', '{}')
d.__dict__.pop('_spot_cache', None)
D5 = '2026-12-05'
e5a = [100.0] * 96
e5a[95] = 1.0
e5b = [100.0] * 96
e5b[0] = 1.0
p5 = dict(d._spot_meta('spot_prices'))
p5[D5] = {'period': 900, 'eur': e5a, 'rate': 25.0, 'rate_day': D5, 'at': 1}
p5['2026-12-06'] = {'period': 900, 'eur': e5b, 'rate': 25.0, 'rate_day': D5, 'at': 1}
d._spot_put('spot_prices', p5)
d.spot_save({'entries': [{'target': 'Charger', 'hours': 0.25, 'from': '00:00', 'to': '00:00'}]})
for hm in ('23:00', '23:45'):
    d.spot_tick(Z.spot_at(D5, hm), fetch_inline=True)
d.spot_tick(Z.spot_at('2026-12-06', '00:00'), fetch_inline=True)
d.spot_tick(Z.spot_at('2026-12-06', '00:15'), fetch_inline=True)
check([f[1] for f in FIRED] == ['on', 'on', 'off'] or [f[1] for f in FIRED] == ['on', 'off'],
      'no off at midnight between two runs that meet: %r' % FIRED)
check('off' not in [f[1] for f in FIRED][:-1], 'off only at the very end: %r' % FIRED)
# an entry removed during a run: switched off at once
FIRED.clear()
d.store.set_meta('spot_plans', '{}')
d.__dict__.pop('_spot_cache', None)
d.spot_save({'entries': [{'target': 'Charger', 'hours': 1, 'from': '00:00', 'to': '00:00', 'contiguous': True}]})
d.spot_tick(Z.spot_at('2026-12-06', '00:05'), fetch_inline=True)
d.spot_save({'entries': []})
d.spot_tick(Z.spot_at('2026-12-06', '00:06'), fetch_inline=True)
check([f[1] for f in FIRED] == ['on', 'off'], 'an entry taken away during its run: off at once: %r' % FIRED)

print('checked on save')
for e, words in (({'target': 'Nothing here', 'hours': 1}, 'choose a socket'),
                 ({'target': 'Boiler', 'hours': 1.1}, 'quarters'),
                 ({'target': 'Boiler', 'hours': 1, 'from': '22:10'}, 'quarter-hour'),
                 ({'target': 'Boiler', 'hours': 9, 'from': '22:00', 'to': '06:00'}, 'does not fit'),
                 ({'target': 'Boiler', 'hours': 1, 'cap': 'cheap'}, 'price limit'),
                 ({'target': '*', 'hours': 1}, 'choose a socket')):
    try:
        d.spot_save({'entries': [e]})
        check(False, 'taken: %r' % e)
    except ValueError as x:
        check(words in str(x), 'refused with %r: %s' % (words, x))
try:
    d.spot_save({'vat_pct': 80})
    check(False, 'VAT 80 % taken')
except ValueError:
    pass

# =============================================================================================
print('the beat\'s cost')
d.spot_save({'enabled': False})
t0 = time.perf_counter()
for _ in range(200000):
    d.spot_beat()
off_us = (time.perf_counter() - t0) / 200000 * 1e6
d.spot_save({'enabled': True, 'entries': [{'target': 'Boiler', 'hours': 2, 'from': '22:00', 'to': '06:00'}]})
before = len(CALLS)
d._spot_next = time.time() + 3600                         # nothing due for an hour
t0 = time.perf_counter()
for _ in range(200000):
    d.spot_beat()
on_us = (time.perf_counter() - t0) / 200000 * 1e6
print('  the beat: %.3f us off, %.3f us on with nothing due' % (off_us, on_us))
check(off_us < 5 and on_us < 5, 'the beat costs %.2f / %.2f us' % (off_us, on_us))
check(len(CALLS) == before, 'nothing fetched while nothing was due')
t0 = time.perf_counter()
d.spot_plan_all(Z.spot_at(D4, '12:00'))
d.spot_switch(Z.spot_at(D4, '12:00'))
print('  a planning pass: %.2f ms' % ((time.perf_counter() - t0) * 1000))

# =============================================================================================
print('an administrator\'s only')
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
        with urllib.request.urlopen(req, timeout=30) as r:
            return r.status, json.loads(r.read() or b'{}')
    except urllib.error.HTTPError as e:
        return e.code, json.loads(e.read() or b'{}')


d.account_add('owner', 'admin', 'owner pass 12', must_change=False, quiet=True)
d.account_add('olga', 'operator', 'olga pass 1234', must_change=False, quiet=True)
S = call('/api/auth/login', {'name': 'owner', 'password': 'owner pass 12'})[1].get('token') or ''
SO = call('/api/auth/login', {'name': 'olga', 'password': 'olga pass 1234'})[1].get('token') or ''
for who, tok in (('an operator', SO), ('nobody', '')):
    code, _ = call('/api/spot', None, tok)
    check(code == 403, 'GET by %s: %s' % (who, code))
    code, _ = call('/api/spot', {'action': 'save', 'enabled': False, 'session': tok}, tok)
    check(code == 403, 'POST by %s: %s' % (who, code))
check(d.spot_enabled(), 'still on after the refusals')
code, out = call('/api/spot', None, S)
check(code == 200 and out.get('enabled') and len(out.get('days') or []) == 2, 'GET by the administrator: %s %r' % (code, list(out)))
code, out = call('/api/spot', {'action': 'save', 'enabled': False, 'session': S}, S)
check(code == 200 and out.get('enabled') is False, 'switched off by the administrator')
code, out = call('/api/spot', {'action': 'fetch', 'session': S}, S)
check(code == 400 and 'switched off' in out.get('error', ''), 'no fetch by hand while off: %s %r' % (code, out))
code, out = call('/api/spot', {'action': 'save', 'entries': [{'target': 'Boiler', 'hours': 30}], 'session': S}, S)
check(code == 400, 'a bad entry refused: %s' % code)

shutil.rmtree(str(W), ignore_errors=True)
print('FAILED: %d' % len(bad) if bad else 'all good')
sys.exit(1 if bad else 0)
