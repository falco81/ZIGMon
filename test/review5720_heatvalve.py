#!/usr/bin/env python3
"""(5.72) A heated room's Stream Deck items say how far its heads are open ("valve", 0-100): the mean of the heads
that say it and are online, None when none does. The Stream Deck's heating looks draw it.

    python3 test/review5720_heatvalve.py < /dev/null

Every name here is made up.
"""
import re
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent
sys.argv = ['zigmon']
sys.path.insert(0, str(HERE))
import zigmon                                               # noqa: E402

bad = []


def check(ok, what):
    print(('ok   ' if ok else 'FAIL ') + what)
    if not ok:
        bad.append(what)


f = getattr(zigmon.Daemon, 'deck_room_valve', None)
check(callable(f), 'Daemon.deck_room_valve exists')
if callable(f):
    check(f([]) is None and f(None) is None, 'no heads: None')
    check(f([{'position': None}, {'position': 'x'}, {'position': True}]) is None, 'nothing numeric: None')
    check(f([{'position': 40.0}]) == 40, 'one head')
    check(f([{'position': 30}, {'position': 45}]) == 38, 'the mean, rounded: %r' % f([{'position': 30}, {'position': 45}]))
    check(f([{'position': 80, 'online': False}, {'position': 20}]) == 20, 'an offline head is left out')
    check(f([{'position': 140}, {'position': -5}]) == 50, 'clamped to 0-100')
    check(f([{'position': float('nan')}, {'position': 10}]) == 10, 'NaN left out')
src = (HERE / 'zigmon.py').read_text(encoding='utf-8')
body = src[src.index('    def _deck_house_items(self, rooms):'):]
body = body[:body.index("add('heat:room:%s'")]
check(re.search(r"extra\['valve'\] = self\.deck_room_valve\(r\.get\('valves'\)\)", body) is not None,
      'the room items carry it (heat:temp and heat:room share extra)')
check("'position': num('position', 'pi_heating_demand', 'valve_position')" in src, 'a head says its position')

print()
print('FAILED: %d' % len(bad) if bad else 'Heat valve: every check passed')
sys.exit(1 if bad else 0)
