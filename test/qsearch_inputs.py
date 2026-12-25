#!/usr/bin/env python3
"""(5.89) Every search or filter box over a list in web/index.php is the one search box (qsAttach): the funnel and
the x, Ctrl+Space, the suggestions, AND / OR / -not / field:value - the same on every page. A box that looks like
one (type=search, or a placeholder that starts "Find", "Filter" or "Search") and is not given to qsAttach fails
here, so a new list cannot come with a search of its own. The navigators are not lists and are left out: the
header's "Find anything" (#app-find), Settings' own find (#ctl-find) and the "/" finder (#findinput).

The gateway's own pages (esp32/ZigmonGateway/web/app.js) too: every box there that looks like one is qsAttach's and
searched with qsCompile, and the core and the box there are web/index.php's byte for byte (between the same
"qsearch core" / "qsearch box" marker lines), with their look (.qs-*) in its app.css.

    python3 test/qsearch_inputs.py

Reads the file only; nothing is run.
"""
import re
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent
PAGE = (HERE / 'web' / 'index.php').read_text()
NAVIGATORS = {'app-find', 'ctl-find', 'findinput'}
LOOKS = re.compile(r'^\s*(find|filter|search)\b', re.I)
bad, seen = [], []

lines = PAGE.split('\n')
# the boxes written in the page itself
for m in re.finditer(r'<input\b[^>]*>', PAGE):
    tag = m.group(0)
    kind = re.search(r'\btype="([^"]*)"', tag)
    ph = re.search(r'\bplaceholder="([^"]*)"', tag)
    if not ((kind and kind.group(1) == 'search') or (ph and LOOKS.match(ph.group(1)))):
        continue
    box = re.search(r'\bid="([^"]*)"', tag)
    name = box.group(1) if box else ''
    line = PAGE.count('\n', 0, m.start()) + 1
    if name in NAVIGATORS:
        continue
    seen.append(name or 'line %d' % line)
    if not name:
        bad.append('line %d: a search box with no id - nothing can give it to qsAttach' % line)
    elif not re.search(r"qsAttach\(\$\('%s'\)" % re.escape(name), PAGE):
        bad.append('line %d: #%s is a search box that is not qsAttach\'s' % (line, name))

# the boxes made by the script: a variable given type search, a find/filter placeholder, or a zText one
made = [re.compile(r"\b(\w+)\.type\s*=\s*'search'"),
        re.compile(r"\b(\w+)\.placeholder\s*=\s*'(?:find|filter|search)", re.I),
        re.compile(r"\b(\w+)\s*=\s*zText\([^,]*,\s*'(?:find|filter|search)", re.I)]
skip = re.compile(r"^\s*(//|\*|/\*)")
done = set()
for i, text in enumerate(lines):
    if skip.match(text) or '<input' in text:
        continue
    for rx in made:
        for m in rx.finditer(text):
            var = m.group(1)
            if (var, i) in done or var in ('ev', 'e'):
                continue
            # the same box named twice on one line or the next (type, then its placeholder)
            if any((var, j) in done for j in range(i - 3, i)):
                done.add((var, i))
                continue
            done.add((var, i))
            seen.append('%s (line %d)' % (var, i + 1))
            after = '\n'.join(lines[i:i + 90])
            if not re.search(r'qsAttach\(%s\b' % re.escape(var), after):
                bad.append('line %d: %s is a search box that is not qsAttach\'s' % (i + 1, var))

# and the component itself says so where it is defined, for whoever adds the next list
if 'EVERY search or filter box over a list on this page is this one' not in PAGE:
    bad.append('the comment over qsAttach that says every list\'s search must use it has gone')
for need in ('function qsParse(', 'function qsCompile(', 'function qsAttach(', '// ---- qsearch core (begin) ----',
             '// ---- qsearch core (end) ----'):
    if need not in PAGE:
        bad.append('missing: ' + need)

# ---- the gateway's own pages (esp32/ZigmonGateway/web/app.js): the same box, the same core, byte for byte
GW = (HERE / 'esp32' / 'ZigmonGateway' / 'web' / 'app.js').read_text()
GW_CSS = (HERE / 'esp32' / 'ZigmonGateway' / 'web' / 'app.css').read_text()
gw_seen = []
for a, b in (('// ---- qsearch core (begin) ----', '// ---- qsearch core (end) ----'),
             ('// ---- qsearch box (begin) ----', '// ---- qsearch box (end) ----')):
    if a not in GW or b not in GW:
        bad.append('the gateway page has no %s ... %s' % (a, b))
    elif PAGE[PAGE.index(a):PAGE.index(b)] != GW[GW.index(a):GW.index(b)]:
        bad.append('the gateway\'s copy between "%s" and "%s" differs from web/index.php\'s: copy it over unchanged' % (a, b))
if 'EVERY search or filter box over a list on these pages is this one' not in GW:
    bad.append('the comment over the gateway\'s qsAttach that says every list\'s search must use it has gone')
for need in ('.qs-pop', '.qs-btns', '.qs-foot', '.qs-row.on'):
    if need not in GW_CSS:
        bad.append('the gateway\'s app.css has no ' + need)
gw_lines = GW.split('\n')
# a box: an input made with type search, or with a placeholder that starts Find / Filter / Search (h() or textIn())
gw_box = re.compile(r"\bconst\s+(\w+)\s*=\s*(?:h\('input[^']*'|textIn\([^,]*),\s*\{[^}]*(?:type:\s*'search'|placeholder:\s*'(?:find|filter|search))", re.I)
gw_any = re.compile(r"(?:type:\s*'search'|placeholder:\s*'(?:find|filter|search))", re.I)
for i, text in enumerate(gw_lines):
    if skip.match(text):
        continue
    m = gw_box.search(text)
    if not m:
        if gw_any.search(text) and 'input' in text:
            bad.append('gateway line %d: a search box the test cannot name (write it as const box = h(\'input\', {...}))' % (i + 1))
        continue
    var = m.group(1)
    gw_seen.append('%s (app.js line %d)' % (var, i + 1))
    if not re.search(r'qsAttach\(%s\b' % re.escape(var), '\n'.join(gw_lines[i:i + 90])):
        bad.append('gateway line %d: %s is a search box that is not qsAttach\'s' % (i + 1, var))
    if not re.search(r'qsCompile\(%s\.value\b' % re.escape(var), '\n'.join(gw_lines[i:i + 90])):
        bad.append('gateway line %d: %s is not searched with qsCompile' % (i + 1, var))
print('%d search boxes on the gateway\'s pages: %s' % (len(gw_seen), ', '.join(gw_seen)))
if len(gw_seen) < 3:
    bad.append('only %d search boxes found on the gateway\'s pages - the test has stopped seeing them' % len(gw_seen))

print('%d search boxes looked at: %s' % (len(seen), ', '.join(seen)))
for b in bad:
    print('FAIL ' + b)
if len(seen) < 18:
    bad.append('only %d search boxes found - the test has stopped seeing them' % len(seen))
    print('FAIL ' + bad[-1])
print('FAILED: %d' % len(bad) if bad else 'all good')
sys.exit(1 if bad else 0)
