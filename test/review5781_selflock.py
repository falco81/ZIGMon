#!/usr/bin/env python3
"""(5.78.1, gateway 1.6.1) A Tuya lock that locks itself again (no lock datapoint, the JZ cabinet locks) offers
Open only - Unlock did the same and read as "stays open" - and a rule, a button or a deck key saved with Unlock
still opens it: ZIGMon sends Open. The gateway side (its actions, Unlock taken as Open, the re-describe event) is
checked in its source here; the Stream Deck key takes the item's first action when the one chosen is gone.

    python3 test/review5781_selflock.py < /dev/null

Every name here is made up.
"""
import json
import sys
import tempfile
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent
W = Path(tempfile.mkdtemp(prefix='zigmon-selflock-'))
bad = []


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
    'db_file': str(W / 'z.db'), 'api_port': 20743, 'api_host': '127.0.0.1', 'token_file': str(W / 'token'),
    'pin': '', 'sensors': [], 'plugs': [], 'mqtt_host': '', 'log_file': '', 'state_dir': str(W / 'state'),
    'blacklist': 0, 'public_view': False, 'deck_dir': str(W / 'nodeck'), 'webproxy': 0})
d = zigmon.Daemon()
d.notify = lambda *a, **k: None
GW = 'aa11bb22cc33'
lock = {'id': 'tuyalock.cab', 'type': 'lock', 'name': 'Cabinet', 'module': 'tuyalock', 'actions': ['open', 'refresh'],
        'confirm': ['open']}
d.store.set_meta('esp_gateways', json.dumps([
    {'id': GW, 'name': 'GW-Two', 'enabled': True,
     'described': {'at': 1, 'modules': [{'id': 'tuyalock', 'name': 'Tuya locks', 'enabled': True, 'entities': [lock]}]}}]))
sent = []
d._esp_call = lambda row, method, path, body=None, **k: (sent.append(body) or (202, {'ok': True, 'job': 'j1'}))
ok, words = d.esp_command(GW, 'tuyalock.cab', 'unlock')
check(sent and sent[-1].get('action') == 'open', 'a saved Unlock is sent as Open: %r %r' % (sent[-1:], words))
d.esp_command(GW, 'tuyalock.cab', 'open')
check(sent[-1].get('action') == 'open', 'Open as Open')
ok, words = d.esp_command(GW, 'tuyalock.cab', 'lock')
check(not ok and 'takes open, refresh' in words, 'no Lock: %r' % words)

print('the gateway: Open only when it locks itself, Unlock taken as Open, described again when that changes')
cpp = (HERE / 'esp32' / 'ZigmonGateway' / 'mod_tuyalock.cpp').read_text()
check('if (!selfLocks) { a.add("unlock"); a.add("lock"); }' in cpp and 'if (!selfLocks) c.add("unlock");' in cpp,
      'its actions and confirms')
check('if (act == A_UNLOCK && !mapping(*l).lockDp) act = A_OPEN;' in cpp, 'a stale Unlock opens')
check('events::emitEntity(entityId(*l).c_str(), "described");' in cpp, 'the re-describe event')
check('if (b >= 0 && b > battery) battery = b;' in cpp, 'the battery: the highest of a job (the motor reads low)')
check('BATTERY_WAIT_MS' in cpp and 'while (t->battery < 0 &&' in cpp, 'after opening: it waits for the battery report')
src = (HERE / 'zigmon.py').read_text()
check("one.get('what') == 'described'" in src, 'ZIGMon describes it again on that event')
ts = (HERE / 'streamdeck' / 'src' / 'core' / 'views.ts').read_text()
check('if (want && it.actions.includes(want as ItemAction)) return want as ItemAction;' in ts and
      'return it.actions[0] ?? null;' in ts, 'the deck: a press chosen that is gone falls to the first action (Open)')

if bad:
    print('\n%d FAILED' % len(bad))
    sys.exit(1)
print('\nall passed')
