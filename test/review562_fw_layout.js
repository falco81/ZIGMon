// The page half of test/review562_fw_layout.py: the Firmware page's two partition cards share one footer layout -
// their Download buttons at the same height and the same place in the card (left), the other actions to the right,
// the cards equally high and their footers at the bottom; on a desktop and on a phone. And the Storage card's
// download icons (System page) in one column. Prints one JSON line: {bad: [...], said: [...], checked: n}.
const { chromium } = require('playwright');
const cfg = JSON.parse(process.env.H_CFG);
const out = {bad: [], said: [], checked: 0};
const ok = (cond, what) => { out.checked++; if (!cond) out.bad.push(what); return cond; };
const near = (a, b, tol) => Math.abs(a - b) <= (tol || 1.5);

const VIEWS = [['desktop', 1280, 800], ['tablet', 900, 900], ['phone', 390, 844]];

// in the page: the Running and Other partition cards, their Download buttons and the rest of their footers
function measure() {
  const r = (e) => { const b = e.getBoundingClientRect(); return {x: b.x, y: b.y, w: b.width, h: b.height, r: b.right, b: b.bottom}; };
  const cards = Array.from(document.querySelectorAll('#view .card')).filter((c) => {
    const t = (c.querySelector('h2') || {}).textContent || '';
    return /^Running/.test(t) || /^Other partition/.test(t);
  });
  return cards.map((c) => {
    const foot = c.querySelector(':scope > .card-foot');
    const btns = foot ? Array.from(foot.querySelectorAll('button')).filter((b) => b.getClientRects().length) : [];
    const dl = btns.find((b) => b.textContent.trim() === 'Download');
    const pad = parseFloat(getComputedStyle(c).paddingBottom);
    return {title: c.querySelector('h2').textContent, card: r(c), pad, foot: foot ? r(foot) : null,
      dl: dl ? r(dl) : null, others: btns.filter((b) => b !== dl).map((b) => Object.assign(r(b), {text: b.textContent.trim()}))};
  });
}

async function firmware(b, state, [vname, w, hgt]) {
  const W = state + ' ' + vname + ': ';
  const ctx = await b.newContext({viewport: {width: w, height: hgt}});
  const p = await ctx.newPage();
  const errors = [];
  p.on('pageerror', (e) => errors.push(String(e).slice(0, 300)));
  try {
    await p.goto('http://127.0.0.1:' + cfg.ports[state] + '/#/firmware');
    await p.waitForFunction(() => Array.from(document.querySelectorAll('#view .card h2')).some((h) => /^Other partition/.test(h.textContent)), null, {timeout: 15000});
    await p.waitForTimeout(400);
    const m = await p.evaluate('(' + measure + ')()');
    if (!ok(m.length === 2, W + 'two partition cards: ' + JSON.stringify(m.map((c) => c.title)))) return;
    const [run, oth] = m;
    if (!ok(run.dl && oth.dl, W + 'a Download button on both cards: ' + JSON.stringify([!!run.dl, !!oth.dl]))) return;
    const rel = (c) => c.dl.x - c.card.x;
    // the same place in the card: the left of the footer, at the card's padding
    ok(near(rel(run), rel(oth)), W + 'Download at the same x in its card: ' + rel(run).toFixed(1) + ' vs ' + rel(oth).toFixed(1));
    ok(near(rel(run), parseFloat(run.pad)) || rel(run) < 40, W + 'Download at the left of the footer: ' + rel(run).toFixed(1));
    ok(near(run.dl.w, oth.dl.w) && near(run.dl.h, oth.dl.h), W + 'the two Download buttons alike: ' + JSON.stringify([run.dl, oth.dl]));
    for (const c of m) {
      // the footer at the bottom of its card, the other actions to the right of Download (or below it, wrapped)
      ok(near(c.foot.b, c.card.b - c.pad, 2), W + c.title + ': the footer at the bottom: ' + c.foot.b.toFixed(1) + ' vs ' + (c.card.b - c.pad).toFixed(1));
      for (const o of c.others) ok(o.x >= c.dl.r - 1 || o.y >= c.dl.b - 1, W + c.title + ': "' + o.text + '" right of Download');
    }
    const sideBySide = near(run.card.y, oth.card.y, 2) && oth.card.x > run.card.r - 1;
    if (vname === 'desktop') ok(sideBySide, W + 'the cards side by side');
    if (sideBySide) {
      ok(near(run.card.h, oth.card.h), W + 'the cards equally high: ' + run.card.h.toFixed(1) + ' vs ' + oth.card.h.toFixed(1));
      ok(near(run.dl.y, oth.dl.y), W + 'the Download buttons at the same y: ' + run.dl.y.toFixed(1) + ' vs ' + oth.dl.y.toFixed(1));
    } else {
      ok(vname !== 'desktop' && oth.card.y > run.card.b, W + 'stacked (a narrow window)');
    }
    out.said.push(W + 'Download at ' + rel(run).toFixed(0) + '/' + rel(oth).toFixed(0) + ' px in its card, y ' + run.dl.y.toFixed(0) + '/' + oth.dl.y.toFixed(0) +
      (oth.others.length ? ', then ' + oth.others.map((o) => '"' + o.text + '"').join(', ') : ''));
    // the page fits the phone: nothing wider than the window
    const sw = await p.evaluate(() => document.documentElement.scrollWidth);
    ok(sw <= w + 1, W + 'no horizontal scroll: ' + sw);
    ok(!errors.length, W + 'page errors: ' + errors.join(' | '));
  } catch (e) {
    ok(false, W + String(e).slice(0, 300));
  } finally {
    await ctx.close();
  }
}

// the Storage card (System): the partition table's download icons in one column at the right of their rows
async function storage(b, state, [vname, w, hgt]) {
  const W = state + ' system ' + vname + ': ';
  const ctx = await b.newContext({viewport: {width: w, height: hgt}});
  const p = await ctx.newPage();
  try {
    await p.goto('http://127.0.0.1:' + cfg.ports[state] + '/#/system');
    await p.waitForSelector('#view .st-card', {timeout: 15000});
    await p.evaluate(() => document.querySelectorAll('#view .st-table').forEach((d) => { d.open = true; }));
    await p.waitForTimeout(300);
    const m = await p.evaluate(() => Array.from(document.querySelectorAll('#view .st-table button.st-dl')).map((e) => {
      const b = e.getBoundingClientRect(), td = e.closest('td').getBoundingClientRect();
      return {r: b.right, w: b.width, h: b.height, cy: b.y + b.height / 2, tdr: td.right, tdcy: td.y + td.height / 2};
    }));
    if (!ok(m.length >= 3, W + 'download icons in the partition table: ' + m.length)) return;
    ok(m.every((x) => near(x.r, m[0].r)), W + 'the download icons in one column: ' + m.map((x) => x.r.toFixed(0)).join(','));
    ok(m.every((x) => near(x.w, m[0].w) && near(x.h, m[0].h)), W + 'the download icons alike');
    ok(m.every((x) => near(x.cy, x.tdcy, 3)), W + 'each icon centred in its row');
  } catch (e) {
    ok(false, W + String(e).slice(0, 300));
  } finally {
    await ctx.close();
  }
}

(async () => {
  const b = await chromium.launch();
  try {
    for (const state of Object.keys(cfg.ports))
      for (const v of VIEWS) await firmware(b, state, v);
    for (const v of [VIEWS[0], VIEWS[2]]) await storage(b, 'app', v);
  } finally {
    await b.close();
  }
  console.log(JSON.stringify(out));
})();
