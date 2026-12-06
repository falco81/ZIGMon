#!/usr/bin/env python3
"""(5.70.2) A strip's socket picker says each socket's own name, never "socket 1".

Sockets told apart by a bare number (PlugX4-Room-1 ... -4) were listed as "socket 1" ... "socket 4" in the
picker and on its button. Now the button keeps a short name only where it says something (AppleTV, PS5), else
the socket's whole name; the open list always shows each socket's whole name.

    python3 test/review5702_socknames.py < /dev/null

Every name here is made up.
"""
import json
import re
import subprocess
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent
bad = []


def check(ok, what):
    print(('ok   ' if ok else 'FAIL ') + what)
    if not ok:
        bad.append(what)
    return ok


page = (HERE / 'web' / 'index.php').read_text()
m = re.search(r'^function boxShortNames\(sockets\) \{.*?^\}', page, re.S | re.M)
check(m, 'boxShortNames is on the page')
js = m.group(0) + """
const r = {num: boxShortNames(['PlugX4-Room-1', 'PlugX4-Room-2', 'PlugX4-Room-3'].map(n => ({name: n}))),
           named: boxShortNames(['PlugX4-Den-AppleTV', 'PlugX4-Den-PS5'].map(n => ({name: n})))};
console.log(JSON.stringify(r));
"""
got = json.loads(subprocess.run(['node', '-e', js], capture_output=True, text=True, timeout=60).stdout)
check(got['num'] == ['PlugX4-Room-1', 'PlugX4-Room-2', 'PlugX4-Room-3'], 'numbered sockets: their own names: %r' % got['num'])
check(not any('socket ' in x for x in got['num']), 'never "socket N"')
check(got['named'] == ['AppleTV', 'PS5'], 'named sockets: still the short names on the button: %r' % got['named'])
check("el('span', 'boxdd-n', s.name)" in page, 'the open list: each socket\'s whole name')

if bad:
    print('\n%d FAILED' % len(bad))
    sys.exit(1)
print('\nall passed')
