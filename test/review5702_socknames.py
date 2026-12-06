#!/usr/bin/env python3
"""(5.70.2) How a strip's socket picker calls the sockets: as it always was, or by their own names - a setting.

Off (the default, as 5.70.1): a short name that says something (AppleTV, PS5) stays; sockets told apart only by
a number are "socket 1" ... "socket 4". On (Settings: strip_socket_names): the open list shows each socket's
whole name, and the line beside the action does too where the short name would be only a number.

    python3 test/review5702_socknames.py < /dev/null

Every name here is made up.
"""
import json
import re
import subprocess
import sys
import tempfile
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent
W = Path(tempfile.mkdtemp(prefix='zigmon-socknames-'))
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
    'db_file': str(W / 'z.db'), 'api_port': 20740, 'api_host': '127.0.0.1', 'token_file': str(W / 'token'),
    'pin': '', 'sensors': [], 'plugs': [], 'mqtt_host': '', 'log_file': '', 'state_dir': str(W / 'state'),
    'blacklist': 0, 'public_view': False, 'deck_dir': str(W / 'nodeck'), 'webproxy': 0})

print('the setting')
check(zigmon.CONFIG.get('strip_socket_names') is False, 'off by default - the picker as it always was')
d = zigmon.Daemon()
d.notify = lambda *a, **k: None
rc = d.runtime_config().get('strip_socket_names') or {}
check(rc.get('kind') == 'switch', 'a switch under Settings: %r' % rc.get('kind'))
d.store.set_meta('managed', json.dumps({'plugs': [
    {'name': 'PlugX4-Room-%d' % i, 'host': '10.9.9.5', 'switch_id': i - 1, 'kind': 'plug', 'enabled': True}
    for i in (1, 2, 3)], 'sensors': []}))
d.reload_devices()
p = d.plug_by_name('PlugX4-Room-2')
box = d.box_view(p)
check(box and box.get('own_names') is False, 'the page is told: off - %r' % (box or {}).get('own_names'))
zigmon.CONFIG['strip_socket_names'] = 1
check(d.box_view(p).get('own_names') is True, 'set on: the page is told so')
zigmon.CONFIG['strip_socket_names'] = False

print('the page')
page = (HERE / 'web' / 'index.php').read_text()
m = re.search(r'^function boxShortNames\(sockets, own\) \{.*?^\}', page, re.S | re.M)
if check(m, 'boxShortNames(sockets, own) is on the page'):
    js = m.group(0) + """
const num = ['PlugX4-Room-1', 'PlugX4-Room-2', 'PlugX4-Room-3'].map(n => ({name: n}));
const named = ['PlugX4-Den-AppleTV', 'PlugX4-Den-PS5'].map(n => ({name: n}));
console.log(JSON.stringify({numOff: boxShortNames(num), numOn: boxShortNames(num, true),
                            namedOff: boxShortNames(named), namedOn: boxShortNames(named, true)}));
"""
    got = json.loads(subprocess.run(['node', '-e', js], capture_output=True, text=True, timeout=60).stdout)
    check(got['numOff'] == ['socket 1', 'socket 2', 'socket 3'], 'off: numbered sockets as before: %r' % got['numOff'])
    check(got['numOn'] == ['PlugX4-Room-1', 'PlugX4-Room-2', 'PlugX4-Room-3'], 'on: their own names: %r' % got['numOn'])
    check(got['namedOff'] == got['namedOn'] == ['AppleTV', 'PS5'], 'a short name that says something stays either way: %r' % got)
check("short = boxShortNames(socks, box.own_names === true)" in page, 'the picker asks the setting')
check("el('span', 'boxdd-n', box.own_names === true ? s.name : short[i])" in page,
      'the open list: the whole names when on, the short ones (as before) when off')
check(re.search(r"\['strip_socket_names', 'A strip\\u2019s sockets by their own names',", page),
      'the setting is on the Settings card, beside the strip\'s other one')

if bad:
    print('\n%d FAILED' % len(bad))
    sys.exit(1)
print('\nall passed')
