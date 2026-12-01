#!/usr/bin/env python3
"""ZIGMon's side of esp32/PROTOCOL.md 20: "Fallback rules from ZIGMon" - ZIGMon translates those of its own rules and
button bindings that a gateway can run by itself while ZIGMon is down, and sends them signed.

  * the translation: a press of the gateway's own button (BLE, the board's, a GPIO button heard as "<name> double")
    and a reading of its own entity (a BLE sensor, a BLE motion / door sensor - the key ZIGMon reads, inverted where
    ZIGMon inverts it -, an I2C sensor's attr) -> on / off / toggle of its own switch or lamp, or a Shelly plug on the
    LAN without a password and without HTTPS; an action group whose every member it reaches; "then wait" kept as the
    wait (acted on only if still true), the cooldown kept;
  * left out, each with its reason, never approximated: a Zigbee source or target, another gateway's, a BLE tag
    followed across gateways, a code heard by the IR / 433 MHz receiver, a scene, every plug at once, a group with one
    member it cannot reach, a lock, a plug with a password (the password never travels), a plug over HTTPS, a
    monitor-only plug, a pulse, a second condition, a clock window, presence, the day's average, "must hold for", a
    way-back threshold, an hourly limit, a switched-off rule, a comparison always or never true of a yes/no;
  * at most 32 (the rest said "over the gateway's 32 rules"); the hash stable, changed by a change;
  * the pushes: off by default (nothing sent, even to a gateway whose firmware takes them); on: sent once, not again
    while the same (nor when hello says the gateway already holds it), again when a rule changes (no more often than
    every 30 s), never to a firmware without "fallback" in hello; a 404 remembered; switched off: an empty set once to
    a gateway that holds one, then nothing;
  * the hand-over: what the rules did during the outage read once (hello's fallback_seq moved on), said as events, the
    plug they switched read again at once; not read again for the same log;
  * hello's flags kept; the per-gateway view: N synced, when, what was not translated and why.

    python3 test/esp_fallback.py < /dev/null

Needs nothing running. Every name, address and id here is made up (192.0.2.x, 0x00158d00000000xx).
"""
import json
import sys
import threading
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent
sys.argv = ['zigmon']
sys.path.insert(0, str(HERE))
import zigmon                                               # noqa: E402

LOG = []
zigmon.log = lambda msg, level='info', *a, **k: LOG.append('%s %s' % (level, msg))
bad = []


def check(ok, what):
    if not ok:
        bad.append(what)
        print('  FAILED: ' + what)
    return ok


GW, OTHER = 'a1b2c3d4e5f6', 'ffeeddccbbaa'
ENTS = [
    {'id': 'blesense.hall_button', 'type': 'button', 'input': True, 'module': 'blesense', 'name': 'Hall button',
     'presses': ['press', 'double_press', 'long_press', 'hold_press']},
    {'id': 'blesense.dimmer', 'type': 'button', 'input': True, 'module': 'blesense', 'name': 'Dimmer',
     'presses': ['press', 'rotate_left', 'rotate_right']},
    {'id': 'gpio.relay', 'type': 'switch', 'module': 'gpio', 'name': 'Relay', 'actions': ['on', 'off', 'toggle']},
    {'id': 'gpio.doorbell', 'type': 'binary_sensor', 'module': 'gpio', 'name': 'Doorbell', 'device_class': 'button'},
    {'id': 'blesense.hall_motion', 'type': 'binary_sensor', 'module': 'blesense', 'name': 'Hall motion', 'device_class': 'motion'},
    {'id': 'blesense.front_door', 'type': 'binary_sensor', 'module': 'blesense', 'name': 'Front door', 'device_class': 'door'},
    {'id': 'i2c.room', 'type': 'sensor', 'module': 'i2c', 'name': 'Room', 'value_attr': 'temperature',
     'attrs': [{'key': 'temperature', 'type': 'number'}, {'key': 'humidity', 'type': 'number'}, {'key': 'chip', 'type': 'string'}]},
    {'id': 'yeelock.front', 'type': 'lock', 'module': 'yeelock', 'name': 'Front lock', 'actions': ['lock', 'unlock']},
    {'id': 'lightremote.lamp', 'type': 'light', 'module': 'lightremote', 'name': 'Lamp', 'actions': ['on', 'off', 'toggle', 'set']},
    {'id': 'ir.tv', 'type': 'button', 'module': 'ir', 'name': 'TV power', 'actions': ['press']},
]
PLUGS = {
    'Plug-Kitchen': {'host': '192.0.2.10', 'switch_id': 0, 'password': False, 'tls': False, 'monitor_only': False, 'gen': 3},
    'Plug-Secret': {'host': '192.0.2.11', 'switch_id': 0, 'password': True, 'tls': False, 'monitor_only': False, 'gen': 2},
    'Plug-TLS': {'host': '192.0.2.12', 'switch_id': 0, 'password': False, 'tls': True, 'monitor_only': False, 'gen': 2},
    'Plug-Watch': {'host': '192.0.2.13', 'switch_id': 0, 'password': False, 'tls': False, 'monitor_only': True, 'gen': 2},
    'Plug-Old': {'host': 'plug-old.lan:8080', 'switch_id': 1, 'password': False, 'tls': False, 'monitor_only': False, 'gen': 1},
}
E = lambda eid, gw=GW: 'esp:%s:%s' % (gw, eid)
B = lambda dev, act, plug, do='toggle', **k: dict({'device': dev, 'action': act, 'plug': plug, 'do': do, 'enabled': True}, **k)


def R(rid, dev, key, op, value, plug, do='on', **k):
    r = {'id': rid, 'device': dev, 'key': key, 'op': op, 'value': value, 'plug': plug, 'do': do, 'cooldown_s': 0,
         'from': '', 'to': '', 'window_end': '', 'for_s': 0, 'after_s': 0, 'back': None, 'mode': 'abs', 'max_per_hour': 0,
         'when': '', 'enabled': True}
    r.update(k)
    return r


BINDINGS = [
    B(E('blesense.hall_button'), 'press', 'Plug-Kitchen'),                               # 0 yes
    B(E('blesense.hall_button'), 'double_press', E('gpio.relay'), 'on'),                 # 1 yes
    B(E('blesense.hall_button'), 'long_press', 'Plug-Secret'),                           # 2 password
    B(E('gpio.received'), 'Doorbell double', E('lightremote.lamp')),                     # 3 yes: a GPIO button
    B(E('ir.received'), 'NEC 0x20DF10EF', 'Plug-Kitchen'),                               # 4 a code
    B('0x00158d0000000001', 'single', 'Plug-Kitchen'),                                   # 5 Zigbee source
    B(E('blesense.x_button', OTHER), 'press', 'Plug-Kitchen'),                           # 6 another gateway
    B(E('blesense.hall_button'), 'hold_press', 'zb:0x00158d0000000002:state'),           # 7 Zigbee target
    B(E('blesense.hall_button'), 'press', 'scene:evening'),                              # 8 scene
    B(E('blesense.hall_button'), 'press', 'Plug-Kitchen', 'pulse', pulse_ms=2000),       # 9 pulse
    B(E('blesense.hall_button'), 'press', E('yeelock.front'), 'on'),                     # 10 lock
    B(E('blesense.hall_button'), 'press', 'Plug-Kitchen', enabled=False),                # 11 off
    B(E('blesense.dimmer'), '*', E('gpio.relay')),                                       # 12 any of a dimmer
    B(E('blesense.hall_button'), 'long_press', 'act:g1', 'off'),                         # 13 group: 2 rules
    B(E('blesense.hall_button'), 'long_press', 'act:g2', 'off'),                         # 14 group with a password
    B(E('blesense.hall_button'), 'press', 'Plug-TLS'),                                   # 15 HTTPS
    B(E('blesense.hall_button'), 'press', 'Plug-Watch'),                                 # 16 monitor-only
    B(E('blesense.hall_button'), 'press', 'Plug-Old', 'on'),                             # 17 yes, Gen1
    B('esp:tag:1a2b3c4d', 'press', 'Plug-Kitchen'),                                      # 18 a BLE tag
    B(E('blesense.hall_button'), 'press', '*lights'),                                    # 19 every light
]
GROUPS = [{'id': 'g1', 'name': 'Downstairs', 'members': [E('gpio.relay'), 'Plug-Kitchen'], 'enabled': True},
          {'id': 'g2', 'name': 'Everything', 'members': [E('gpio.relay'), 'Plug-Secret'], 'enabled': True}]
RULES = [
    R('aa000001', E('blesense.hall_motion'), 'occupancy', '==', 0, 'Plug-Kitchen', 'off', after_s=120),   # yes, waits
    R('aa000002', E('blesense.front_door'), 'contact', '==', 0, E('lightremote.lamp'), 'on'),          # yes, inverted
    R('aa000003', E('i2c.room'), 'temperature', '>=', 25, E('gpio.relay'), 'on', cooldown_s=300),      # yes, attr
    R('aa000004', E('i2c.room'), 'temperature', '>', 30, E('gpio.relay'), 'on', device2=E('blesense.hall_motion'),
      key2='occupancy', op2='==', value2=1),                                                            # a second
    R('aa000005', E('i2c.room'), 'temperature', '>', 30, E('gpio.relay'), 'on', **{'from': '22:00', 'to': '06:00'}),
    R('aa000006', E('i2c.room'), 'temperature', '>', 30, E('gpio.relay'), 'on', when='away'),
    R('aa000007', E('i2c.room'), 'temperature', '>', 30, E('gpio.relay'), 'on', for_s=60),
    R('aa000008', E('i2c.room'), 'temperature', '>', 30, E('gpio.relay'), 'on', back=28),
    R('aa000009', E('i2c.room'), 'temperature', '>', 30, E('gpio.relay'), 'on', mode='delta24'),
    R('aa00000a', E('i2c.room'), 'temperature', '>', 30, E('gpio.relay'), 'on', max_per_hour=4),
    R('aa00000b', E('i2c.room'), 'temperature', '>', 30, E('gpio.relay'), 'on', enabled=False),
    R('aa00000c', '0x00158d0000000003', 'temperature', '>', 30, E('gpio.relay'), 'on'),                # Zigbee source
    R('aa00000d', E('i2c.room'), 'chip', '>', 30, E('gpio.relay'), 'on'),                              # not a number
    R('aa00000e', E('i2c.room'), 'temperature', '<', 18, 'Plug-TLS', 'on'),                            # HTTPS plug
    R('aa00000f', E('blesense.hall_motion'), 'occupancy', '>=', 0, 'Plug-Kitchen', 'off'),             # always true
    R('aa000010', E('blesense.hall_motion'), 'state', '!=', 0, 'Plug-Old', 'toggle', cooldown_s=10),   # yes: state
]


def compile_now(rules=RULES, bindings=BINDINGS, plugs=PLUGS):
    return zigmon.esp_fallback_compile(GW, ENTS, rules, bindings, GROUPS, plugs, label=lambda s: str(s))


print('the translation')
got = compile_now()
items = got['rules']
by_src = lambda src: [x for x in items if x['src'] == src]
why = {(s['kind'], s['label']): s['why'] for s in got['skipped']}
skips = [s['why'] for s in got['skipped']]
press = [x for x in items if x['on'] == 'press']
cond = [x for x in items if x['on'] == 'cond']
check(len(press) == 6, 'six press rules (two of a group): %r' % [(x['src'], x['press'], x['target']) for x in press])
check(any(x['press'] == 'press' and x['target'] == {'shelly': '192.0.2.10', 'ch': 0, 'gen': 2} and x['do'] == 'toggle' for x in press),
      'a BLE button toggles a Shelly plug over its Gen2 API (a Gen3 is Gen2+)')
check(any(x['press'] == 'double_press' and x['target'] == {'entity': 'gpio.relay'} and x['do'] == 'on' for x in press),
      'a double press switches its own GPIO relay on')
check(any(x['src'] == 'gpio.doorbell' and x['press'] == 'double_press' and x['target'] == {'entity': 'lightremote.lamp'} for x in press),
      'a GPIO button heard as "Doorbell double" becomes a press of gpio.doorbell, double_press')
grp = [x for x in press if x['press'] == 'long_press' and x['do'] == 'off']
check(len(grp) == 2 and {json.dumps(x['target'], sort_keys=True) for x in grp} == {
    '{"entity": "gpio.relay"}', '{"ch": 0, "gen": 2, "shelly": "192.0.2.10"}'} and grp[0]['id'] != grp[1]['id'],
      'an action group whose members it reaches: one rule per member: %r' % grp)
check(any(x['target'] == {'shelly': 'plug-old.lan:8080', 'ch': 1, 'gen': 1} and x['do'] == 'on' for x in press), 'a Gen1 plug with its port and switch id')
check(not any(x.get('wait_s') for x in press), 'a press never waits')
check(len(cond) == 4, 'four reading rules: %r' % cond)
pir = [x for x in cond if x['src'] == 'blesense.hall_motion' and x['do'] == 'off']
check(len(pir) == 1 and pir[0]['op'] == '==' and pir[0]['value'] == 0.0 and pir[0]['attr'] == '' and pir[0].get('wait_s') == 120
      and 'cooldown_s' not in pir[0], '"then wait" 120 s kept as the wait: %r' % pir)
door = [x for x in cond if x['src'] == 'blesense.front_door']
check(len(door) == 1 and door[0]['op'] == '==' and door[0]['value'] == 1.0,
      'contact == 0 (open) is the door sensor\'s raw value 1 (ZIGMon inverts it): %r' % door)
temp = [x for x in cond if x['src'] == 'i2c.room']
check(len(temp) == 1 and temp[0]['attr'] == 'temperature' and temp[0]['op'] == '>=' and temp[0]['value'] == 25 and temp[0]['cooldown_s'] == 300,
      'a threshold on an attr, >= as written, its cooldown: %r' % temp)
st = [x for x in cond if x['src'] == 'blesense.hall_motion' and x['do'] == 'toggle']
check(len(st) == 1 and st[0]['op'] == '==' and st[0]['value'] == 1.0 and st[0]['cooldown_s'] == 10, 'state != 0 is state == 1: %r' % st)
for i in items:
    check(len(i['id']) <= 16 and zigmon.re.match(r'^[a-z0-9_]+$', i['id']), 'an id the gateway takes: %r' % i['id'])
    check(len(i['name'].encode('utf-8')) <= 32, 'a name of at most 32 bytes: %r' % i['name'])
check(len({i['id'] for i in items}) == len(items), 'every id once')
words = '\n'.join(skips)
for frag, what in (('Plug-Secret has a password - it is not given to the gateway', 'a plug with a password'),
                   ('the gateway\'s rules do not match codes', 'a code heard by the IR receiver'),
                   ('0x00158d0000000001 is a Zigbee device', 'a Zigbee source'),
                   ('is on another ESP32 gateway', 'another gateway\'s button'),
                   ('zb:0x00158d0000000002:state is a Zigbee device - only ZIGMon\'s coordinator reaches it', 'a Zigbee target'),
                   ('scene:evening is a scene', 'a scene'),
                   ('"pulse" is not on, off or toggle', 'a pulse'),
                   ('is a lock - never opened or locked by a fallback rule', 'a lock'),
                   ('switched off', 'a switched-off binding or rule'),
                   ('any action of a dimmer', 'any action of a dimmer'),
                   ('the group act:g2: Plug-Secret has a password', 'a group with a member it cannot reach'),
                   ('reached over HTTPS', 'a plug over HTTPS'),
                   ('Plug-Watch is monitor-only', 'a monitor-only plug'),
                   ('a BLE tag followed across gateways', 'a BLE tag'),
                   ('every plug at once', 'every light at once'),
                   ('a second condition', 'a second condition'),
                   ('a clock window', 'a clock window'),
                   ('waits for people', 'presence'),
                   ('the day\'s average', 'delta24'),
                   ('"must hold for"', 'for_s'),
                   ('a way-back threshold', 'back'),
                   ('an hourly limit', 'max per hour'),
                   ('the gateway does not read "chip"', 'a key that is not a number'),
                   ('always true of a yes/no reading', 'a condition always true of a yes/no')):
    check(frag in words, 'left out with its reason: %s (%r)' % (what, frag))
check(len(got['skipped']) == 14 + 13, 'every one not translated is listed: %d' % len(got['skipped']))
check(all(s['why'] and s['label'] for s in got['skipped']), 'each with words')
check(sum(t['n'] for t in got['translated']) == len(items), 'translated: the counts add up')
check('password' not in json.dumps(items).lower().replace('"password"', ''), 'nothing of a password in the rules')

print('the bound, the hash')
many = [B(E('blesense.hall_button'), 'press', E('gpio.relay'), 'toggle', note=i) for i in range(40)]
many = [dict(b, action=['press', 'double_press', 'long_press', 'hold_press'][i % 4], plug=[E('gpio.relay'), E('lightremote.lamp'), 'Plug-Kitchen', 'Plug-Old'][i // 4 % 4],
             do=['on', 'off', 'toggle'][i // 16 % 3]) for i, b in enumerate(many)]
big = zigmon.esp_fallback_compile(GW, ENTS, [], many, GROUPS, PLUGS)
check(len(big['rules']) == 32, 'at most 32 rules: %d' % len(big['rules']))
check(sum(1 for s in big['skipped'] if 'over the gateway\'s 32 rules' in s['why']) == len(many) - 32 - sum(
    1 for s in big['skipped'] if 'over' not in s['why']), 'the rest said "over the gateway\'s 32 rules"')
p1 = zigmon.esp_fallback_payload(got)
p2 = zigmon.esp_fallback_payload(compile_now())
check(p1['hash'] == p2['hash'] and len(p1['hash']) == 16 and p1['grace_s'] == 60 and p1['v'] == 1, 'the hash is stable')
changed = [dict(r) for r in RULES]
changed[2]['value'] = 26
check(zigmon.esp_fallback_payload(compile_now(rules=changed))['hash'] != p1['hash'], 'a changed threshold changes the hash')
check(zigmon.esp_fallback_payload(zigmon.esp_fallback_compile(GW, ENTS, [], [], [], {}))['hash'] == '', 'nothing to run: an empty set, no hash')
check(len(json.dumps(zigmon.esp_fallback_payload(big))) < 16384, 'the body fits the gateway\'s 16 KB')


# ---- the pushes, against a fake gateway ------------------------------------------------------------------------
class FakeStore(object):
    def __init__(self):
        self.meta, self.events, self.devs = {}, [], {}

    def get_meta(self, k):
        return self.meta.get(k)

    def set_meta(self, k, v):
        self.meta[k] = v

    def meta_json(self, k):
        return json.loads(self.meta.get(k) or '[]')

    def add_event(self, kind, text, level='info', device=None, *a, **k):
        self.events.append((kind, text, level, device))

    def device(self, d):
        return self.devs.get(d)


class Fake(zigmon.EspGateways):
    def __init__(self):
        self.store = FakeStore()
        self.calls, self.answers, self.polled = [], {}, []
        self.plugs = {}
        for name, p in PLUGS.items():
            cfg = {'host': p['host'], 'switch_id': p['switch_id'], 'tls': p['tls'], 'monitor_only': p['monitor_only']}
            if p['password']:
                cfg['password'] = 'not-a-real-password-1'
            ps = zigmon.PlugState(name, cfg)
            ps.info = {'gen': p['gen']}
            self.plugs[name] = ps

    rules = lambda self: self.store.meta_json('rules')
    bindings = lambda self: self.store.meta_json('bindings')
    action_groups = lambda self: self.store.meta_json('action_groups')
    pretty_device = lambda self, d: (self.store.device(d) or {}).get('name') or d
    target_label = lambda self, s: str(s)
    bump = lambda self: None

    def poll_plug(self, p, force=False):
        self.polled.append((p.name, force))

    def _esp_call(self, row, method, path, obj=None, timeout=None, raw=None):
        self.calls.append((method, path, obj))
        a = self.answers.get((method, path.split('?')[0]))
        if isinstance(a, Exception):
            raise a
        if callable(a):
            return 200, a(obj, path)
        return 200, a if a is not None else {'ok': True, 'hash': (obj or {}).get('hash', ''), 'stored': True}


f = Fake()
f.store.meta.update(rules=json.dumps(RULES), bindings=json.dumps(BINDINGS), action_groups=json.dumps(GROUPS))
row = {'id': GW, 'name': 'Fake-Hall', 'enabled': True, 'boot': 'b001',
       'described': {'modules': [{'id': 'all', 'entities': ENTS}]}}
f.store.meta['esp_gateways'] = json.dumps([row])
rt = f._esp_rt_of(GW)
rt['hello'] = f._esp_hello_clean({'fw': '1.3.3', 'fallback': 1, 'fallback_hash': '', 'fallback_seq': 0})
check(rt['hello'].get('fallback') == 1 and rt['hello'].get('fallback_hash') == '' and rt['hello'].get('fallback_seq') == 0, 'hello: the flags kept')
check(f._esp_hello_clean({'fallback': True, 'fallback_hash': 'x' * 40}).get('fallback') is None, 'hello: a bool is not a format')
check(f._esp_hello_clean({'fallback': 1, 'fallback_hash': 'ZZ;drop'})['fallback_hash'] == '', 'hello: a hash that is not hex is none')

print('off by default')
row = f.esp_row(GW)
check(not f.esp_fallback_on(row), 'off by default')
check(not f._esp_fallback_push(row, rt) and not f.calls, 'off: nothing sent, though its firmware takes them')
v = f.esp_fallback_view(row, rt)
check(v['on'] is False and v['fits'] is True and 'skipped' not in v, 'off: the view says so, no translation made')

print('on')
f.esp_fallback_set(GW, True, 'admin')
row = f.esp_row(GW)
check(f.esp_fallback_on(row) and any('fallback rules from ZIGMon on' in e[1] for e in f.store.events), 'switched on, said as an event')
check(f._esp_fallback_push(row, rt, now=1000) and len(f.calls) == 1, 'on: sent')
m, path, body = f.calls[-1]
check(m == 'POST' and path == '/fallback-rules' and body['v'] == 1 and len(body['rules']) == len(items) and body['grace_s'] == 60,
      'POST /fallback-rules with the translation')
check('not-a-real-password-1' not in json.dumps(body) and not any('not-a-real-password-1' in x for x in LOG), 'no password in the body or the log')
check(not f._esp_fallback_push(row, rt, now=1040) and len(f.calls) == 1, 'the same set: not sent again')
rt.pop('fb_hash', None)
rt['hello']['fallback_hash'] = body['hash']
check(not f._esp_fallback_push(row, rt, now=1100) and len(f.calls) == 1, 'hello says it holds it already: not sent')
v = f.esp_fallback_view(row, rt)
check(v['on'] and v['n'] == len(items) and v['in_sync'] and v['synced'] == len(items) and v['at'] == 1000 and len(v['skipped']) == 27,
      'the view: N synced, when, in sync, what was not: %r' % {k: v[k] for k in ('n', 'synced', 'at', 'in_sync')})
check(any('password' in s['why'] for s in v['skipped']), 'the view says why a rule was not translated')
# a rule changed: sent again, not before 30 s after the last look
changed = [dict(r) for r in RULES]
changed[2]['value'] = 27
f.store.meta['rules'] = json.dumps(changed)
rt['fb_sig_at'] = 0
check(not f._esp_fallback_push(row, rt, now=1110) and len(f.calls) == 1, 'a change: not more often than every 30 s')
check(f._esp_fallback_push(row, rt, now=1131) and len(f.calls) == 2, 'a change: sent again')
check(f.calls[-1][2]['hash'] != body['hash'], 'with its new hash')
check(not f._esp_fallback_push(row, rt, now=1200) and len(f.calls) == 2, 'and then not again')

print('the translation is made only when what it is made of changed')
made = []
real = zigmon.esp_fallback_compile
zigmon.esp_fallback_compile = lambda *a, **k: made.append(1) or real(*a, **k)
try:
    for i in range(5):
        rt['fb_sig_at'] = 0
        f._esp_fallback_push(row, rt, now=2000 + 31 * i)
        f.esp_fallback_view(row, rt)
    check(not made, 'nothing changed: not translated again (%d)' % len(made))
    f.store.meta['bindings'] = json.dumps(BINDINGS[:3])
    rt['fb_sig_at'] = 0
    f._esp_fallback_push(row, rt, now=3000)
    check(len(made) == 1, 'a binding changed: translated once')
finally:
    zigmon.esp_fallback_compile = real

print('a firmware without them, a 404')
f2 = Fake()
f2.store.meta.update(f.store.meta)
rt2 = f2._esp_rt_of(GW)
rt2['hello'] = f2._esp_hello_clean({'fw': '1.3.2'})
f2.store.meta['esp_gateways'] = json.dumps([dict(row, fallback=True)])
check(not f2._esp_fallback_push(f2.esp_row(GW), rt2, now=1) and not f2.calls, 'no "fallback" in hello: never sent')
rt2['hello'] = f2._esp_hello_clean({'fw': '1.3.3', 'fallback': 1})
f2.answers[('POST', '/fallback-rules')] = zigmon.EspError('http', 'not found', status=404)
check(not f2._esp_fallback_push(f2.esp_row(GW), rt2, now=100) and rt2.get('fb_api') is False, 'a 404: remembered')
check(not f2._esp_fallback_push(f2.esp_row(GW), rt2, now=200) and len(f2.calls) == 1, 'and not asked again')

print('switched off: taken back once')
f.esp_fallback_set(GW, False, 'admin')
row = f.esp_row(GW)
n0 = len(f.calls)
check(f._esp_fallback_push(row, rt, now=5000) and len(f.calls) == n0 + 1 and f.calls[-1][2]['rules'] == [] and f.calls[-1][2]['hash'] == '',
      'off: an empty set to the gateway that holds one')
check(not f._esp_fallback_push(row, rt, now=6000) and len(f.calls) == n0 + 1, 'then nothing')

print('the hand-over: what they did while ZIGMon was away')
f.store.devs[E('gpio.relay')] = {'name': 'Fake relay'}
f.answers[('GET', '/fallback-rules')] = lambda obj, path: {'v': 1, 'fired': [
    {'seq': 1, 'at': 1795900000, 'rule': 'b_1', 'name': 'Hall button press', 'do': 'toggle', 'target': '192.0.2.10', 'kind': 'shelly', 'ok': True, 'msg': 'done'},
    {'seq': 2, 'at': 1795900060, 'rule': 'r_aa000003', 'name': 'Room warm', 'do': 'on', 'target': 'gpio.relay', 'kind': 'entity', 'ok': False, 'msg': 'busy'}]}
rt['hello']['fallback_seq'] = 2
row = f.esp_row(GW)
n0 = len(f.calls)
check(f._esp_fallback_report(row, rt) == 2, 'two firings read')
check(f.calls[n0][:2] == ('GET', '/fallback-rules?after=0'), 'GET /fallback-rules?after=0: %r' % (f.calls[n0][:2],))
ev = [e for e in f.store.events if 'stood in for ZIGMon' in e[1]]
check(len(ev) == 2 and 'Plug-Kitchen' in ev[0][1] and ev[0][2] == 'info' and 'Fake relay' in ev[1][1] and ev[1][2] == 'warn',
      'each said as an event (the plug by its name, a failure as a warning): %r' % ev)
until = time.time() + 3
while time.time() < until and not f.polled:
    time.sleep(0.02)
check(f.polled == [('Plug-Kitchen', True)], 'the plug they switched read again at once: %r' % f.polled)
row = f.esp_row(GW)
check(row.get('fb_seen') == {'boot': 'b001', 'seq': 2}, 'how far it was read, kept')
n0 = len(f.calls)
check(f._esp_fallback_report(row, rt) == 0 and len(f.calls) == n0, 'not read again for the same log')
rt['hello']['fallback_seq'] = 3
f.answers[('GET', '/fallback-rules')] = lambda obj, path: {'v': 1, 'fired': [{'seq': 3, 'name': 'x', 'do': 'on', 'target': 'gpio.relay', 'kind': 'entity', 'ok': True}]} \
    if path.endswith('after=2') else {'fired': []}
check(f._esp_fallback_report(f.esp_row(GW), rt) == 1, 'only what is new')

print('the page')
php = (HERE / 'web' / 'index.php').read_text()
for frag in ('Fallback rules from ZIGMon', "action: 'fallback'", 'espShFallback', "['fallback', 'Fallback'"):
    check(frag in php, 'index.php: %s' % frag)

print()
if bad:
    print('%d FAILED' % len(bad))
    sys.exit(1)
print('esp fallback: all good')
