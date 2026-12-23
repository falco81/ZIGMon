#!/usr/bin/env python3
"""ZIGMon 5.86: a gateway renamed on its own System page (a report: "when I rename the device, ZIGMon should find out by
itself and rename everything") - ZIGMon's name follows the gateway's when it was the gateway's name before; a name given
in ZIGMon stays. The decision (EspGateways._esp_follow_name) and its use in the gateway's loop, where the hello is read.
"""
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(HERE))
import zigmon  # noqa: E402

bad = []


def check(ok, what):
    if not ok:
        bad.append(what)
        print('  FAILED: ' + what)


f = getattr(zigmon.EspGateways, '_esp_follow_name', None)
check(callable(f), 'no _esp_follow_name')
if callable(f):
    row = {'id': 'a1b2c3d4e5f6', 'name': 'SLZB-06U', 'hello': {'name': 'SLZB-06U'}}
    got = f(row, 'ZigBeeGW3')
    check(got.get('name') == 'ZigBeeGW3' and got.get('gw_name') == 'ZigBeeGW3' and got.get('_was') == 'SLZB-06U',
          'renamed on the gateway: ZIGMon follows: %r' % got)
    row2 = {'id': 'a1b2c3d4e5f6', 'name': 'Workshop radio', 'gw_name': 'SLZB-06U'}
    got = f(row2, 'ZigBeeGW3')
    check('name' not in got and got.get('gw_name') == 'ZigBeeGW3', 'a name given in ZIGMon stays: %r' % got)
    got = f({'name': 'ZigBeeGW3', 'gw_name': 'ZigBeeGW3'}, 'ZigBeeGW3')
    check(got == {}, 'the same name: nothing to change: %r' % got)
    got = f({'name': 'SLZB-06U', 'hello': {'name': 'SLZB-06U'}}, 'SLZB-06U')
    check(got == {'gw_name': 'SLZB-06U'}, 'first look: what it said is kept, nothing renamed: %r' % got)
    check(f({'name': 'X'}, '') == {} and f({'name': 'X'}, None) == {}, 'no name said: nothing')
    got = f({'name': 'SLZB-06U', 'gw_name': 'SLZB-06U'}, 'Bad\x00Name<script>')
    check('\x00' not in (got.get('name') or ''), 'the name cleaned: %r' % got)
src = (HERE / 'zigmon.py').read_text()
loop = src[src.index('    def _esp_loop(self, gwid, gen):'):]
loop = loop[:loop.index('\n    def ')]
check('_esp_follow_name(row, rt[\'hello\'].get(\'name\'))' in loop and '_esp_sync_devices(row)' in loop,
      'the gateway loop follows the name and renames its devices')
act = src[src.index("        if act == 'rename':\n            label = esp_words(body.get('name'), 40)"):]
act = act[:act.index("        if act in ('enable', 'disable'):")]
check('_esp_push_name' in act, 'a ZIGMon rename is sent to the gateway')
push = src[src.index('    def _esp_push_name(self, gwid, label):'):]
push = push[:push.index('\n    @staticmethod')]
check("'/config', {'section': 'system', 'values': {'name'" in push and 'gw_name=' in push,
      'POST /config system.name, then what the gateway says is remembered')
print('review586 follow the gateway\'s name: ' + ('all good' if not bad else 'FAILED: %d' % len(bad)))
sys.exit(1 if bad else 0)
