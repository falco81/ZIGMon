#!/usr/bin/env python3
"""The ZIGMon side of three Stream Deck keys: Security alerts, Power & cost, Gateway health.

  * permissions: "energy", "gateways" and "alerts_mute" are off by default (and for an installation
    saved before they existed); without "energy" / "gateways" a deck is shown neither item (no data),
    the Security alerts count follows "status", as the other status keys;
  * the open security alerts: the Wi-Fi sniffers' (kept 24 h) and Suricata's 24 h count on the server
    in front, weighed none / low / medium / high - an evil twin, a weak twin, a deauthentication or
    disassociation flood high whatever the gateway's level; one arriving is pushed to the decks at once;
    alert_link() and the key's link: the newest of the most serious, '#alerts/<id>';
  * hushing from the key: only with "alerts_mute", always held; the hush holds the notifications back
    but every alert is still recorded; unmute;
  * Power & cost: the house's total, the last hour from the minute ring, today's kWh from the counters'
    summary (none from yesterday's), the cost at Settings' price - none without one;
  * Gateway health: ok / warn / crit by the documented rules, "2/3", the problems by name, never an address.

    PYTHONPATH=. python3 test/deck_house_status.py < /dev/null

No broker, gateway or web server is needed. Every name and address here is made up.
"""
import os
import sys
import time
import types
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent.parent))
sys.argv = ['zigmon']
import zigmon                                            # noqa: E402

zigmon.load_config()
DB = '/tmp/zigmon-house-status-check.db'
for ext in ('', '-wal', '-shm'):
    try:
        os.remove(DB + ext)
    except OSError:
        pass
zigmon.CONFIG.update({'db_file': DB, 'api_port': 19763, 'token_file': '/tmp/zigmon-house-status-token',
                      'plugs': [], 'sensors': [], 'pin': '1234', 'price_per_kwh': None, 'currency': 'CZK'})
bad = []


def check(ok, what):
    print(('ok    ' if ok else 'FAIL  ') + what)
    if not ok:
        bad.append(what)


def has(name):
    """A part of the new code: missing on the old one, which fails the check instead of stopping here."""
    if not hasattr(zigmon.Daemon, name):
        check(False, 'zigmon has %s' % name)
        return False
    return True


d = zigmon.Daemon()
d.store.flush = getattr(d.store, 'flush', lambda: None)


def item(caps, iid):
    return next((it for it in d.deck_shown(caps, True) if it['id'] == iid), None)


def caps_with(**on):
    c = d.deck_default_caps()
    for k, v in on.items():
        c[k] = {'on': v}
    return c


print('permissions')
base = d.deck_default_caps()
for c in ('energy', 'gateways', 'alerts_mute'):
    check(c in d.DECK_CAPS and base.get(c) == {'on': False}, '%s is a capability, off by default: %r' % (c, base.get(c)))
try:
    got = d._deck_clean_caps({'energy': {'on': True}, 'gateways': {'on': False}, 'alerts_mute': {'on': True}})
    check(got['energy'] == {'on': True} and got['alerts_mute'] == {'on': True} and got['gateways'] == {'on': False},
          'the page may switch them: %r' % {k: got[k] for k in ('energy', 'gateways', 'alerts_mute')})
except ValueError as e:
    check(False, 'the page may switch them: %s' % e)
old = dict(base)
for c in ('energy', 'gateways', 'alerts_mute'):
    old.pop(c, None)                                     # an installation saved before they existed

d.plugs = {'Lampa': types.SimpleNamespace(name='Lampa', cfg={}, output=1, device_id='shelly-1', flat={}, generated=0, online=True, error='', stale=False)}
d.power_now = lambda: {'total': 431.5, 'sockets': 400.0, 'lights': 31.5, 'sockets_on': 1, 'lights_on': 1}
d._energy_busy = True                                    # no counting thread in this test
d.esp_rows = lambda: [{'id': 'aaaaaaaaaaa1', 'name': 'Garaz', 'address': '192.0.2.10:443'}]
d._esp_rt_of = lambda gwid: {'online': True, 'last_ok': time.time(), 'states': {}, 'hello': {}}
d._esp_rfw_gw = lambda row, rt: None
d._deck_gw_kept = None                                   # (the page's check of the caps above made the catalogue)
d._deck_items_kept = None
for caps, what in ((base, 'default'), (old, 'saved before')):
    d._deck_items_kept = None
    check(item(caps, 'house:energy') is None and item(caps, 'status:gateways') is None,
          'off (%s): no Power & cost and no Gateway health item at all' % what)
d._deck_items_kept = None
check(item(caps_with(energy=True), 'house:energy') is not None, 'energy on: Power & cost shown')
d._deck_items_kept = None
check(item(caps_with(gateways=True), 'status:gateways') is not None, 'gateways on: Gateway health shown')
d._deck_items_kept = None
check(item(caps_with(status=False), 'security:alerts') is None, 'status off: no Security alerts count')
d._deck_items_kept = None
sec = item(base, 'security:alerts')
check(sec is not None, 'status on (the default): the Security alerts count is shown')
if sec is not None:
    out = d.deck_item_out(base, sec, True)
    check(out.get('act', {}).get('mute', {}).get('allowed') is False and out['act']['mute'].get('hold') is True,
          'its mute is not allowed without alerts_mute, and held: %r' % out.get('act'))
    out = d.deck_item_out(caps_with(alerts_mute=True), sec, True)
    check(out.get('act', {}).get('mute', {}).get('allowed') is True, 'alerts_mute on: allowed')

print('the open security alerts')
if has('sec_wifi_severity'):
    check(d.sec_wifi_severity('evil_twin', 'warn') == 'high', 'an evil twin is high, whatever its level')
    check(d.sec_wifi_severity('deauth_flood', 'warn') == 'high', 'a deauthentication flood is high')
    check(d.sec_wifi_severity('weak_twin', 'warn') == 'high', 'a weaker twin of your SSID is high')
    check(d.sec_wifi_severity('probe_flood', 'warn') == 'medium', 'a probe flood (warn) is medium')
    check(d.sec_wifi_severity('beacon_flood', 'crit') == 'high', 'any crit is high')
    check([d.sec_ids_severity(p) for p in (1, 2, 3, None)] == ['high', 'medium', 'low', None], 'Suricata 1/2/3: high/medium/low')
if has('sec_alerts_summary'):
    zigmon.proxy_tile_on = lambda dd: False
    s = d.sec_alerts_summary()
    check(s['open'] == 0 and s['severity'] == 'none', 'nothing open: none: %r' % s)
    now = time.time()
    a1 = d.sec_alert_open('wifi', 'probe_flood', 'medium', 'ESP32 gateway Garaz, Wi-Fi: probe flood', ts=now - 90000)
    a2 = d.sec_alert_open('wifi', 'probe_flood', 'medium', 'ESP32 gateway Garaz, Wi-Fi: probe flood from AA:BB:CC:DD:EE:01')
    s = d.sec_alerts_summary()
    check(s['open'] == 1 and s['severity'] == 'medium', 'one older than 24 h is closed, the other medium: %r' % s)
    check('AA:BB' not in (s['latest'] or ''), 'no MAC on the key: %r' % s['latest'])
    d._deck_items_kept = None
    st = item(base, 'security:alerts')['state']
    check(st['attrs']['level'] == 'warn' and st['value'] == 1, 'medium: orange (warn): %r' % st['attrs'].get('level'))
    zigmon.proxy_tile_on = lambda dd: True
    zigmon.proxy_tile_state = lambda dd, admin=False: {'on': True, 'suricata': {'alerts': 7, 'worst': 3}}
    s = d.sec_alerts_summary()
    check(s['open'] == 8 and s['ids'] == 7 and s['severity'] == 'medium', 'Suricata: 7 low on top of it: %r' % s)
    zigmon.proxy_tile_state = lambda dd, admin=False: {'on': True, 'suricata': {'alerts': 2, 'worst': 1}}
    s = d.sec_alerts_summary()
    check(s['severity'] == 'high' and s['link'] == '#approvals/blocked', 'Suricata priority 1: high, its link: %r' % s)
    zigmon.proxy_tile_on = lambda dd: False

print('an evil twin: red, at once, its own link')
if has('alert_link') and has('deck_push_now'):
    d.store.set_meta('deck_enabled', '1')
    d._deck_setup()
    d._deck_active = time.time()
    d._deck_items_kept = None
    d._deck_refresh(force=True)
    before = d._deck_states.get('security:alerts', [0])[0]
    d._deck_refreshed = time.monotonic()                 # a refresh just happened: only a push goes now
    row = {'id': 'aaaaaaaaaaa1', 'name': 'Garaz', 'enabled': True}
    rt = {'wifi_alerts': {}, 'wifi_alert_times': []}
    d._esp_rt_of = lambda gwid: rt
    d._esp_wifi_alert(row, {'what': 'wifi_alert', 'kind': 'evil_twin', 'level': 'warn', 'mac': 'AA:BB:CC:DD:EE:02',
                            'text': 'evil twin of Domov on AA:BB:CC:DD:EE:02', 'channel': 6})
    after = d._deck_states.get('security:alerts', [0, {}])
    check(after[0] > before, 'the decks are told at once (seq %s -> %s), not at the next refresh' % (before, after[0]))
    attrs = (after[1] or {}).get('attrs') or {}
    check(attrs.get('level') == 'crit' and attrs.get('severity') == 'high', 'an evil twin: red (crit, high): %r' % attrs.get('level'))
    newest = d.sec_alerts()[-1]
    check(newest['kind'] == 'evil_twin' and newest['severity'] == 'high', 'kept: %r' % newest)
    check(d.alert_link(newest) == '#alerts/' + newest['id'], 'alert_link: %r' % d.alert_link(newest))
    check(attrs.get('link') == '#alerts/' + newest['id'], "the key's link is the newest of the most serious: %r" % attrs.get('link'))
    check(d.alert_link({'id': 'nothex!'}) == '#alerts' and d.alert_link(None) == '#alerts', 'a bad id: the list')
    ev = [e for e in d.store.events(20, kind='security')] if hasattr(d.store, 'events') else []
    d.store.set_meta('deck_enabled', '0')
    pushed = d.deck_push_now()
    check(pushed is False, 'Stream Deck off: nothing pushed')

print('hushing from the key')
inst = {'id': 'f' * 32, 'name': 'Office PC', 'decks': [{'id': 'DECK1', 'type': 2, 'approved': True}], 'caps': base}
d.store.set_meta('deck_enabled', '1')
d._deck_items_kept = None
code, ans = d.deck_do(inst, {'deck': 'DECK1', 'id': 'security:alerts', 'action': 'mute', 'minutes': 60, 'held_ms': 1600})
check(code == 403 and ans.get('cap') == 'alerts_mute', 'without alerts_mute: refused (%s %r)' % (code, ans.get('error')))
check(not d.alerts_hushed(), 'and nothing hushed')
inst['caps'] = caps_with(alerts_mute=True)
code, ans = d.deck_do(inst, {'deck': 'DECK1', 'id': 'security:alerts', 'action': 'mute', 'minutes': 60})
check(code == 409 and ans.get('hold'), 'not held: asked to hold (%s)' % code)
code, ans = d.deck_do(inst, {'deck': 'DECK1', 'id': 'security:alerts', 'action': 'mute', 'minutes': 60, 'held_ms': 1600})
time.sleep(0.2)
check(code == 200 and d.alerts_hushed(), 'held, with alerts_mute: hushed (%s %r)' % (code, ans.get('error') or ans.get('said')))
until = float(d.store.get_meta('quiet_until') or 0)
check(3500 < until - time.time() <= 3600, 'for an hour: %.0f s' % (until - time.time()))
said = []
real_add = d.store.add_event
d.store.add_event = lambda kind, detail='', level='info', *a, **k: (said.append(str(detail)), real_add(kind, detail, level, *a, **k))[1]
d.notify('a test alert', 'crit', about='security')
check(any('held back while the house is hushed' in x for x in said), 'a notification while hushed is held back')
if has('sec_alert_open'):
    n = len(d.sec_alerts())
    d.sec_alert_open('wifi', 'deauth_flood', 'high', 'ESP32 gateway Garaz, Wi-Fi: deauthentication flood')
    check(len(d.sec_alerts()) == n + 1, 'while hushed an alert is still recorded')
    d._deck_items_kept = None
    st = item(caps_with(alerts_mute=True), 'security:alerts')['state']
    check(isinstance(st['attrs'].get('muted_until'), int), 'the key says until when: %r' % st['attrs'].get('muted_until'))
code, ans = d.deck_do(inst, {'deck': 'DECK1', 'id': 'security:alerts', 'action': 'unmute', 'held_ms': 1600})
time.sleep(0.2)
check(code == 200 and not d.alerts_hushed(), 'unmute: heard again (%s)' % code)

print('Power & cost')
if has('deck_energy_today'):
    now = time.time()
    d._energy_summary = (now, {'plugs': [{'today_wh': 1234.0}, {'today_wh': 766.0}]})
    check(d.deck_energy_today(now) == 2.0, "today's kWh from the counters: %r" % d.deck_energy_today(now))
    d._energy_summary = (now - 2 * 86400, {'plugs': [{'today_wh': 5000.0}]})
    check(d.deck_energy_today(now) is None, "yesterday's summary is not today's")
    check(d.deck_energy_cost(2.0, 6.5) == 13.0 and d.deck_energy_cost(2.0, None) is None
          and d.deck_energy_cost(2.0, 0) is None and d.deck_energy_cost(None, 6.5) is None, 'the cost, only with a price')
    d._energy_summary = (now, {'plugs': [{'today_wh': 1500.0}]})
    d._deck_items_kept = None
    st = item(caps_with(energy=True), 'house:energy')['state']
    check(st['value'] == 431.5 and st['attrs']['kwh_today'] == 1.5 and st['attrs']['cost_today'] is None,
          'no price: power and kWh, no cost: %r' % st['attrs'])
    zigmon.CONFIG['price_per_kwh'] = 6.2
    d._deck_items_kept = None
    st = item(caps_with(energy=True), 'house:energy')['state']
    check(st['attrs']['cost_today'] == 9.3 and st['attrs']['currency'] == 'CZK', 'with a price: 1.5 kWh = 9.30 CZK: %r'
          % st['attrs'])
    m = int(now // 60)
    d._power_minutes = [[m - 70, 100.0], [m - 30, 250.0], [m - 1, 431.5]]
    items = d.deck_items()
    h = d.deck_history(items, ['house:energy'], 3600, 48).get('house:energy')
    check(h is not None and [p[1] for p in h['points']] == [250.0, 431.5], 'the last hour, minute by minute: %r' % h)

print('Gateway health')
if has('esp_health'):
    now = time.time()
    ok_rt = {'online': True, 'last_ok': now - 10, 'states': {}, 'hello': {'rssi': -60}}
    row = {'id': 'aaaaaaaaaaa1', 'name': 'Garaz', 'described': {'modules': [{'id': 'efr32radio'}]}}

    def lv(r=None, **rt):
        return d.esp_health(dict(row, **(r or {})), dict(ok_rt, **rt), now)
    check(lv() == ('ok', ''), 'all fine: ok')
    check(lv(online=False) == ('crit', 'offline'), 'offline: crit')
    check(lv(kind='cert') == ('crit', 'new certificate'), 'another certificate: crit')
    check(lv(states={'efr32radio.status': {'value': 'no_answer'}}) == ('crit', 'radio down'), 'radio not answering: crit')
    check(lv(states={'efr32radio.status': {'value': 'bootloader'}}) == ('crit', 'radio bootloader'), 'radio in bootloader: crit')
    check(lv(online=None) == ('warn', 'not reached yet'), 'not reached yet: warn')
    check(lv(last_ok=now - 900) == ('warn', 'stale'), 'stale: warn')
    check(lv(drops=[now - 100, now - 200, now - 300]) == ('warn', '3 reconnects'), 'three drops in an hour: warn')
    check(lv(drops=[now - 4000] * 5) == ('ok', ''), 'old drops: ok')
    check(lv({'rfw_last': {'state': 'failed'}}) == ('warn', 'radio fw failed'), 'radio update failed: warn')
    check(lv({'fw_last': {'state': 'rolled_back'}}) == ('warn', 'firmware failed'), 'firmware rolled back: warn')
    check(lv(states={'health.diag': {'attrs': {'heap_free': 9000}}}) == ('warn', 'low memory'), 'low memory: warn')
    check(lv(hello={'rssi': -88}) == ('warn', 'weak Wi-Fi'), 'weak Wi-Fi: warn')
    d._esp_rfw_gw = lambda r, rt: {'update': '1.2.0', 'job': None}
    check(lv() == ('warn', 'radio update due'), 'a radio update waiting: warn')
    d._esp_rfw_gw = lambda r, rt: {'update': None, 'job': {'state': 'installing'}}
    check(lv(states={'efr32radio.status': {'value': 'bootloader'}}) == ('warn', 'radio updating'),
          'in its bootloader while installing: only updating')
    d._esp_rfw_gw = lambda r, rt: None
    rows = [dict(row, id='aaaaaaaaaaa1', name='Garaz'), dict(row, id='aaaaaaaaaaa2', name='Pracovna 192.0.2.44'),
            dict(row, id='aaaaaaaaaaa3', name='Sklep'), dict(row, id='aaaaaaaaaaa4', name='Off', enabled=False)]
    rts = {'aaaaaaaaaaa1': dict(ok_rt), 'aaaaaaaaaaa2': dict(ok_rt, online=False), 'aaaaaaaaaaa3': dict(ok_rt, hello={'rssi': -90}),
           'aaaaaaaaaaa4': dict(ok_rt, online=False)}
    d.esp_rows = lambda: rows
    d._esp_rt_of = lambda gwid: rts[gwid]
    d._deck_gw_kept = None
    d._deck_items_kept = None
    st = item(caps_with(gateways=True), 'status:gateways')['state']
    a = st['attrs']
    check(st['value_text'] == '1/3' and a['total'] == 3 and a['level'] == 'crit', 'one of three fine, one offline: red, 1/3: %r'
          % st['value_text'])
    check(a['problems'] == ['Pracovna … · offline', 'Sklep · weak Wi-Fi'] and a['problem_levels'] == ['crit', 'warn'],
          'the worst first, by name - never an address: %r' % a['problems'])

print()
print('%d failed' % len(bad) if bad else 'all passed')
sys.exit(1 if bad else 0)
