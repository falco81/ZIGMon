#!/usr/bin/env python3
"""5.96.4: the rule's target list puts the audio outputs under "Audio" and the "tell me: ..." answers under "Ask it
something" - they were listed among the sockets.

    python3 test/review5964_target_groups.py

Fails before 5.96.4.
"""
import json
import re
import subprocess
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent
src = (HERE / 'web' / 'index.php').read_text()
m = re.search(r'\nfunction optionGroup\(.*?\n\}\n', src, re.S)
js = 'var ICON = new Proxy({}, {get: function () { return "\\u0000never"; }}); function espGroupName(x) { return "gw " + x; }\n' + m.group(0) + r"""
console.log(JSON.stringify(['audio:*', 'audio:88a29ec50dc6', 'tell:weather', 'tell', '*', 'plug-1'].map(function (v) { return optionGroup(v, 'x'); })));
"""
got = json.loads(subprocess.run(['node', '-e', js], capture_output=True, text=True, timeout=30).stdout.strip() or 'null')
want = ['Audio', 'Audio', 'Ask it something', 'Ask it something', 'Sockets', 'Sockets']
ok = got == want
print(('ok    ' if ok else 'FAIL  ') + 'groups: %r (want %r)' % (got, want))
print('review5964 target groups: ' + ('all good' if ok else '1 failed'))
sys.exit(0 if ok else 1)
