#!/usr/bin/env python3
"""(5.62) Settings -> Devices -> Firmware: the board badge of a row ("SMLIGHT SLZB-06Mg26U" under
"esp32s3" in the CHIP · BOARD column) stays inside its cell. It was nowrap in an 80 px column, so it ran
over the SIZE column and "2.1 MB" was drawn on top of it.

Renders the repository table with the dashboard's own <style> in Chromium (node Playwright), rows built
with the classes the page's JavaScript gives them (espFwRender's repository table), at a desktop's
widths and just above the phone layout, and checks:
  * the badge's box lies inside the CHIP · BOARD cell and does not meet the size text's box;
  * the size text is inside its own cell;
  * the columns start at the same x in every row (the header and both data rows).
At a phone's width (the rows wrap as flex) the badge must not meet the size text either."""
import json
import re
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
src = (ROOT / 'web' / 'index.php').read_text(encoding='utf-8')
css = '\n'.join(re.findall(r'<style[^>]*>(.*?)</style>', src, re.S))
bad = []

# the JavaScript must still build the cells this page mirrors
for want in ("el('span', 'espfw-chip')", "el('span', 'espfw-chipn', f.chip)", "'esp-tag info espfw-board'", "el('span', 'espfw-num', sizeText(f.size))",
             "'espfw-tr espfw-th'", "el('div', 'espfw-repo')"):
    if want not in src:
        bad.append('web/index.php no longer builds %s: update this test' % want)


def row(rid, version, chip, board, size, sha, notes):
    badge = '<span class="esp-tag info espfw-board">%s</span>' % board if board else ''
    return ('<div class="espfw-tr" id="%s"><span class="espfw-v"><b>%s</b><span class="esp-tag ok">newest</span></span>'
            '<span class="espfw-chip"><span class="espfw-chipn">%s</span>%s</span><span class="espfw-num">%s</span>'
            '<span class="esp-mono espfw-sha">%s…</span>'
            '<span class="espfw-notes"><span class="esp-tag info espfw-gh-tag">from GitHub, signed</span>%s</span>'
            '<span class="espfw-on"><span class="esp-gwpill on"><i></i>gw-hall</span></span>'
            '<span class="espfw-acts"><button class="btn small" type="button">Update…</button>'
            '<button class="btn small danger" type="button">x</button></span></div>') % (
        rid, version, chip, badge, size, sha, notes)


head = '<div class="espfw-tr espfw-th" id="th">' + ''.join(
    '<span>%s</span>' % x for x in ['Version', 'Chip · board', 'Size', 'SHA-256', 'Notes', 'Running on', '']) + '</div>'
page = ('<!doctype html><html><head><meta charset="utf-8"><style>%s</style></head><body class="body">'
        '<div class="espfw-repo" id="repo">%s%s%s</div></body></html>') % (
    css, head,
    row('g', '1.2.0', 'esp32s3', '', '2.0 MB', '3f1c0a9be2d4', 'release'),
    row('s', '1.2.0', 'esp32s3', 'SMLIGHT SLZB-06Mg26U', '2.1 MB', '9ab7c3d2e1f0', 'release'))

work = Path(tempfile.mkdtemp(prefix='zigmon-fwbadge-'))
(work / 'page.html').write_text(page, encoding='utf-8')
js = r"""
const { chromium } = require('playwright');
(async () => {
  const b = await chromium.launch();
  const out = {};
  for (const w of [1400, 1100, 900, 390]) {
    const pg = await b.newPage({viewport: {width: w, height: 700}});
    await pg.goto('file://' + process.argv[2]);
    out[w] = await pg.evaluate(() => {
      const R = r => ({l: r.left, t: r.top, r: r.right, b: r.bottom});
      const textBox = el => { const g = document.createRange(); g.selectNodeContents(el); return R(g.getBoundingClientRect()); };
      const res = {rows: {}};
      for (const id of ['th', 'g', 's']) {
        const tr = document.getElementById(id);
        res.rows[id] = Array.from(tr.children).map(c => R(c.getBoundingClientRect()));
      }
      const s = document.getElementById('s');
      res.badge = R(s.querySelector('.espfw-board').getBoundingClientRect());
      res.chip = R(s.querySelector('.espfw-chip').getBoundingClientRect());
      res.num = R(s.querySelector('.espfw-num').getBoundingClientRect());
      res.numText = textBox(s.querySelector('.espfw-num'));
      res.grid = getComputedStyle(s).display;
      return res;
    });
    await pg.close();
  }
  console.log(JSON.stringify(out));
  await b.close();
})();
"""
(work / 'badge.js').write_text(js, encoding='utf-8')
got = subprocess.run(['node', str(work / 'badge.js'), str(work / 'page.html')], capture_output=True, text=True,
                     cwd=str(ROOT), timeout=180)
if got.returncode != 0:
    print(got.stderr[-1200:])
    sys.exit(1)
res = json.loads(got.stdout.strip().splitlines()[-1])


def meets(a, b):
    return a['l'] < b['r'] - 0.5 and b['l'] < a['r'] - 0.5 and a['t'] < b['b'] - 0.5 and b['t'] < a['b'] - 0.5


def inside(a, b):
    return a['l'] >= b['l'] - 0.5 and a['r'] <= b['r'] + 0.5


for w, r in sorted(res.items(), key=lambda x: -int(x[0])):
    if meets(r['badge'], r['numText']):
        bad.append('%s px: the board badge %r meets the size text %r' % (w, r['badge'], r['numText']))
    if r['grid'] != 'grid':
        continue                                     # the phone layout: the cells wrap, nothing to align
    if not inside(r['badge'], r['chip']):
        bad.append('%s px: the board badge %r runs out of its cell %r' % (w, r['badge'], r['chip']))
    if not inside(r['numText'], r['num']):
        bad.append('%s px: the size text %r runs out of its cell %r' % (w, r['numText'], r['num']))
    # the data columns start at the same x in every row (the last, the buttons, sizes to its content)
    for i in range(6):
        xs = {round(r['rows'][k][i]['l']) for k in ('th', 'g', 's')}
        if max(xs) - min(xs) > 1:
            bad.append('%s px: column %d starts at %s in the header and the two rows' % (w, i + 1, sorted(xs)))

print('the Firmware table: a board badge stays in the CHIP · BOARD cell, the size readable, the columns aligned')
if bad:
    for b_ in bad:
        print('  FAILED: ' + b_)
    sys.exit(1)
print('all good')
