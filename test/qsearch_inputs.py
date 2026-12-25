#!/usr/bin/env python3
"""(5.89) Every search or filter box over a list in web/index.php is the one search box (qsAttach): the funnel and
the x, Ctrl+Space, the suggestions, AND / OR / -not / field:value - the same on every page. A box that looks like
one (type=search, or a placeholder that starts "Find", "Filter" or "Search") and is not given to qsAttach fails
here, so a new list cannot come with a search of its own. The navigators are not lists and are left out: the
header's "Find anything" (#app-find), Settings' own find (#ctl-find) and the "/" finder (#findinput).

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

print('%d search boxes looked at: %s' % (len(seen), ', '.join(seen)))
for b in bad:
    print('FAIL ' + b)
if len(seen) < 18:
    bad.append('only %d search boxes found - the test has stopped seeing them' % len(seen))
    print('FAIL ' + bad[-1])
print('FAILED: %d' % len(bad) if bad else 'all good')
sys.exit(1 if bad else 0)
