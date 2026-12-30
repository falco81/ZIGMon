#!/usr/bin/env python3
"""5.96.3: a gateway deck tile has a Stream Deck key's press options.

  * kept: hold, byHand, debounce, debounceMs, longMinutes (deck_clean_tile, the plugin's rules);
  * the layout: hold to confirm chosen on the tile, "long" on a switch's tile with a long press (firmware 1.16.3);
  * a press: By hand sent as by_hand; Ignore repeated presses drops one within its time; a long press ("held":1)
    starts ZIGMon's timer for the tile's minutes, or calls a running one off.

    python3 test/review5963_deck_press_opts.py

Fails before 5.96.3.
"""
import sys
import threading
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(HERE))
import zigmon  # noqa: E402

bad = []


def check(ok, what):
    print(('ok    ' if ok else 'FAIL  ') + what)
    if not ok:
        bad.append(what)


E = zigmon.EspGateways
D = zigmon.Daemon
clean = zigmon.deck_clean_tile({'hold': True, 'byHand': True, 'debounce': True, 'debounceMs': 1200, 'longMinutes': 45,
                                'theme': 'classic'})
check(clean.get('hold') is True and clean.get('byHand') is True and clean.get('debounce') is True
      and clean.get('debounceMs') == 1200 and clean.get('longMinutes') == 45, 'the press options kept: %r' % clean)
odd = zigmon.deck_clean_tile({'hold': 'yes', 'byHand': False, 'debounceMs': 50, 'longMinutes': 9999})
check(not any(k in odd for k in ('hold', 'byHand', 'debounceMs', 'longMinutes')), 'what is not valid goes: %r' % odd)

LAMP = {'id': 'zb:lamp', 'name': 'Lamp', 'cap': 'switch', 'kind': 'plug', 'actions': ['toggle', 'on', 'off', 'timer'],
        'state': {'on': False}}


class Fake(object):
    DECK_HOLD_MS = D.DECK_HOLD_MS
    DECK_DEBOUNCE_MS = D.DECK_DEBOUNCE_MS
    esp_deck_slot = E.esp_deck_slot
    esp_deck_look = staticmethod(E.esp_deck_look)
    _esp_deck_slot_look = E._esp_deck_slot_look
    _esp_deck_long_ok = staticmethod(E._esp_deck_long_ok)
    _esp_deck_press = E._esp_deck_press

    def __init__(self, look):
        self.rt = {}
        self.sent = []
        self.row = {'id': 'g1', 'name': 'GW', 'deck_pages': [{'name': 'P', 'cols': 2, 'rows': 2, 'tiles': [dict(look, id='zb:lamp')]}]}

    def esp_deck_layout(self, row):
        return {'rev': 1, 'pages': [{'tiles': [{'id': 'zb:lamp'}]}]}

    def _esp_deck_inst(self, row):
        return {'caps': {}, 'decks': [{'id': 'd1'}]}

    def deck_items(self):
        return [LAMP]

    def deck_do(self, inst, body):
        self.sent.append(dict(body))
        return 200, {'ok': True}

    def _esp_rt_of(self, gid):
        return self.rt

    def _esp_deck_push_safe(self, row, rt):
        pass


f = Fake({'byHand': True})
f._esp_deck_press(f.row, {'tile': 'zb:lamp'})
check(f.sent and f.sent[-1].get('by_hand') is True and f.sent[-1]['action'] == 'toggle', 'By hand sent: %r' % f.sent)

f = Fake({'debounce': True, 'debounceMs': 500})
f._esp_deck_press(f.row, {'tile': 'zb:lamp'})
st, ans = f._esp_deck_press(f.row, {'tile': 'zb:lamp'})
check(len(f.sent) == 1 and ans.get('ignored') is True, 'a second press within 500 ms ignored: %r' % f.sent)
time.sleep(0.6)
f._esp_deck_press(f.row, {'tile': 'zb:lamp'})
check(len(f.sent) == 2, 'one after the time runs')

f = Fake({'longMinutes': 20, 'byHand': True})
f._esp_deck_press(f.row, {'tile': 'zb:lamp', 'held': 1})
check(f.sent[-1].get('action') == 'timer' and f.sent[-1].get('minutes') == 20 and f.sent[-1].get('by_hand') is True,
      'a long press: the timer for 20 min: %r' % f.sent[-1])
f._esp_deck_press(f.row, {'tile': 'zb:lamp'})
check(f.sent[-1].get('action') == 'toggle', 'a short press: as always')
LAMP['state'] = {'on': True, 'attrs': {'off_at': time.time() + 600}}
f._esp_deck_press(f.row, {'tile': 'zb:lamp', 'held': 1})
check(f.sent[-1].get('action') == 'timer' and f.sent[-1].get('cancel') is True and 'by_hand' not in f.sent[-1],
      'a long press while it runs: the timer called off: %r' % f.sent[-1])
LAMP['state'] = {'on': False}
f = Fake({})
f._esp_deck_press(f.row, {'tile': 'zb:lamp', 'held': 1})
check(f.sent[-1].get('action') == 'toggle', 'no long press chosen: "held" changes nothing')

# the layout marks the tile
check(E._esp_deck_long_ok(LAMP, {'longMinutes': 30}) and not E._esp_deck_long_ok(dict(LAMP, cap='view'), {'longMinutes': 30}),
      'long press only on a switch')

print('review5963 deck tile press options: ' + ('all good' if not bad else '%d failed' % len(bad)))
sys.exit(1 if bad else 0)
