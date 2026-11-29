#!/usr/bin/env python3
"""(5.62) The Devices and Events tables mark the row under the mouse, like the other data tables.

Renders the two tables' CSS in Chromium on a small page built from the dashboard's own <style>
and checks a hovered row really gets a background and the accent on its first cell."""
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
src = (ROOT / 'web' / 'index.php').read_text(encoding='utf-8')
css = '\n'.join(re.findall(r'<style[^>]*>(.*?)</style>', src, re.S))
bad = []

page = ('<!doctype html><html><head><style>%s</style></head><body class="body">'
        '<div class="card"><table id="devices-table"><thead><tr><th>Name</th><th>Model</th></tr></thead>'
        '<tbody><tr id="r1"><td>One</td><td>A</td></tr><tr id="r2"><td>Two</td><td>B</td></tr></tbody></table></div>'
        '<div class="card"><table id="events-table"><thead><tr><th>When</th><th>What</th></tr></thead>'
        '<tbody><tr id="e1"><td>now</td><td>x</td></tr></tbody></table></div></body></html>') % css

import json, os, subprocess, tempfile
work = Path(tempfile.mkdtemp(prefix='zigmon-hover-'))
(work / 'page.html').write_text(page, encoding='utf-8')
js = """
const { chromium } = require('playwright');
(async () => {
  const b = await chromium.launch();
  const pg = await b.newPage({viewport: {width: 1200, height: 600}});
  await pg.goto('file://' + process.argv[2]);
  const out = {};
  for (const row of ['r1', 'e1']) {
    const before = await pg.$eval('#' + row, e => getComputedStyle(e).backgroundColor);
    await pg.hover('#' + row + ' td:last-child');
    const after = await pg.$eval('#' + row, e => getComputedStyle(e).backgroundColor);
    const shadow = await pg.$eval('#' + row + ' td:first-child', e => getComputedStyle(e).boxShadow);
    out[row] = [before, after, shadow];
    await pg.mouse.move(0, 0);
  }
  console.log(JSON.stringify(out));
  await b.close();
})();
"""
(work / 'hover.js').write_text(js, encoding='utf-8')
got = subprocess.run(['node', str(work / 'hover.js'), str(work / 'page.html')], capture_output=True, text=True,
                     cwd=str(ROOT), timeout=120)
if got.returncode != 0:
    print(got.stderr[-800:])
    sys.exit(1)
res = json.loads(got.stdout.strip().splitlines()[-1])
for row, (before, after, shadow) in res.items():
    if before == after:
        bad.append('%s: no background under the mouse (%s)' % (row, after))
    if 'inset' not in shadow:
        bad.append('%s: no accent on the first cell (%s)' % (row, shadow))

print('the Devices and Events tables mark the row under the mouse')
if bad:
    for b_ in bad:
        print('  FAILED: ' + b_)
    sys.exit(1)
print('all good')
