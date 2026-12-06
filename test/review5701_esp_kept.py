#!/usr/bin/env python3
"""(5.70.1) A gateway's things kept while their module is switched off on purpose are no warning.

A module switched off on an ESP32 gateway (its Yeelock locks moved to another gateway, its health sensor not
wanted) keeps its devices, marked gone, for when it is on again. The gateway's card counted them with what the
gateway lost by itself and said "4 of its things are gone from it: remove them" under a settled, right setup.
Now the card's count is only what is gone by itself; the kept ones are counted apart (kept_off), and the page
offers "Remove all N" beside them in the gateway's Modules.

    python3 test/review5701_esp_kept.py < /dev/null

Every name here is made up.
"""
import json
import sys
import tempfile
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent
W = Path(tempfile.mkdtemp(prefix='zigmon-espkept-'))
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
    'db_file': str(W / 'z.db'), 'api_port': 20730, 'api_host': '127.0.0.1', 'token_file': str(W / 'token'),
    'pin': '', 'sensors': [], 'plugs': [], 'mqtt_host': '', 'log_file': '', 'state_dir': str(W / 'state'),
    'blacklist': 0, 'public_view': False, 'deck_dir': str(W / 'nodeck'), 'webproxy': 0})
d = zigmon.Daemon()
d.notify = lambda *a, **k: None
d.store.set_meta('esp_gateways', json.dumps([
    {'id': 'aa11bb22cc33', 'name': 'GW-One', 'enabled': True,
     'described': {'at': 1, 'modules': [{'id': 'yeelock', 'name': 'Yeelock locks', 'enabled': False, 'entities': []},
                                        {'id': 'led', 'name': 'Status LED', 'enabled': True, 'entities': []}]},
     'gone': {'yee.a': {'name': 'Lock-A', 'type': 'lock', 'module': 'yeelock', 'at': 1, 'module_off': True},
              'yee.b': {'name': 'Lock-B', 'type': 'lock', 'module': 'yeelock', 'at': 1, 'module_off': True}}},
    {'id': 'dd44ee55ff66', 'name': 'GW-Two', 'enabled': True,
     'described': {'at': 1, 'modules': [{'id': 'ir', 'name': 'Infrared', 'enabled': True, 'entities': []}]},
     'gone': {'ir.tv': {'name': 'TV-Power', 'type': 'button', 'module': 'ir', 'at': 1, 'module_off': False},
              'ir.ac': {'name': 'AC', 'type': 'climate', 'module': 'ir', 'at': 1, 'module_off': True}}}]))
gws = {g['name']: g for g in d.esp_dashboard()['gateways']}
check(gws['GW-One']['gone'] == 0 and gws['GW-One']['kept_off'] == 2,
      'switched off on purpose: no warning, kept apart: %r' % {k: gws['GW-One'][k] for k in ('gone', 'kept_off')})
check(gws['GW-Two']['gone'] == 1 and gws['GW-Two']['kept_off'] == 1,
      'lost by itself: still said: %r' % {k: gws['GW-Two'][k] for k in ('gone', 'kept_off')})
page = (HERE / 'web' / 'index.php').read_text()
check("function espForgetMany(" in page and "'Remove ' + (gone.length === 1 ? 'it' : 'all ' + gone.length)" in page,
      'the page offers to remove all the kept ones at once')
check("rb.classList.add('esp-ref-corner')" in page, 'a lock\'s refresh sits by its state, not on a line of its own')

if bad:
    print('\n%d FAILED' % len(bad))
    sys.exit(1)
print('\nall passed')
