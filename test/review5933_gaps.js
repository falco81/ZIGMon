// The page half of test/review5933_gaps.py: cards, grids and banners stacked one under another always have air between
// them (the Pi's System page had the user cards' window touching the SSH / Add a user grid above), and no list box or
// text area keeps the browser's bare look. cfg.kind: "gw" (a gateway's web page: every page in its menu) or "zigmon"
// (every tab, every Settings section, every section of each gateway's sheet). Prints {bad, checked, seen}.
const { chromium } = require('playwright');
const fs = require('fs');
const cfg = JSON.parse(process.env.H_CFG);
const out = {bad: [], checked: 0, seen: 0};
const ok = (cond, what) => { out.checked++; if (!cond) out.bad.push(what); return cond; };
const wait = (ms) => new Promise((r) => setTimeout(r, ms));
if (cfg.shots) fs.mkdirSync(cfg.shots, {recursive: true});

// the boxes stacked one under another within the same parent closer than MIN px (or overlapping), and the bare controls
const probe = (where) => {
  const MIN = 8;
  const BOX = '.card, .grid, .banner, .tests, .log, .list, .set-card, .ctl-card, .zcard, .panel, .esp-sh-card';
  const vis = (e) => {
    if (e.closest('[hidden]')) return false;
    const r = e.getBoundingClientRect();
    if (r.width < 4 || r.height < 4) return false;
    const cs = getComputedStyle(e);
    return cs.visibility !== 'hidden' && cs.display !== 'none' && +cs.opacity !== 0 && cs.position !== 'absolute' && cs.position !== 'fixed';
  };
  const name = (e) => '<' + e.tagName.toLowerCase() + (e.className && typeof e.className === 'string' ? ' class="' + e.className.trim().split(/\s+/).slice(0, 3).join(' ') + '"' : '') + '>'
    + ' "' + (e.textContent || '').trim().replace(/\s+/g, ' ').slice(0, 40) + '"';
  const bad = [];
  let n = 0;
  const seen = new Set();
  document.querySelectorAll(BOX).forEach((e) => {
    const par = e.parentElement;
    if (!par || seen.has(par) || !vis(e)) return;
    seen.add(par);
    const kids = Array.from(par.children).filter((k) => k.matches(BOX) && vis(k));
    for (let i = 1; i < kids.length; i++) {
      const a = kids[i - 1].getBoundingClientRect(), b = kids[i].getBoundingClientRect();
      // only one under the other: overlapping across, the second below the first's top
      if (b.left >= a.right - 1 || a.left >= b.right - 1 || b.top <= a.top + 1) continue;
      n++;
      const gap = b.top - a.bottom;
      if (gap < MIN) bad.push(where + ': ' + Math.round(gap) + ' px between ' + name(kids[i - 1]) + ' and ' + name(kids[i]));
    }
  });
  // a button (or a row of them) right on the label of the next field
  document.querySelectorAll('.card > button, .card > .row').forEach((x) => {
    if (!vis(x) || x.closest('.card-foot, nav, header, .esp-sh-nav, [role=tablist]')) return;
    const nx = x.nextElementSibling;
    if (!nx || !vis(nx) || !nx.matches('.field')) return;
    const a = x.getBoundingClientRect(), b = nx.getBoundingClientRect();
    if (b.top <= a.top + 1 || b.left >= a.right - 1 || a.left >= b.right - 1) return;
    n++;
    if (b.top - a.bottom < 12) bad.push(where + ': ' + Math.round(b.top - a.bottom) + ' px under the button ' + name(x) + ' to the next field ' + name(nx));
  });
  // the bare list boxes and text areas
  document.querySelectorAll('select, textarea').forEach((e) => {
    if (!vis(e) || e.closest('.esp-sh-sec[data-sec="pscreens"]')) return;
    n++;
    const cs = getComputedStyle(e);
    const why = [];
    if (cs.borderTopStyle === 'inset' || cs.borderTopStyle === 'outset') why.push('bevelled');
    if (parseFloat(cs.borderTopWidth) > 0 && cs.borderTopLeftRadius === '0px') why.push('square corners');
    if (['rgb(255, 255, 255)', 'rgb(59, 59, 59)', 'rgb(240, 240, 240)', 'rgb(239, 239, 239)'].indexOf(cs.backgroundColor) >= 0) why.push('the browser\'s background');
    if (parseFloat(cs.fontSize) < 12) why.push('font ' + cs.fontSize);
    if (e.tagName === 'SELECT' && !e.multiple && (cs.appearance || cs.webkitAppearance) !== 'none') why.push('the browser\'s own arrow');
    if (why.length) bad.push(where + ': bare ' + name(e) + ' - ' + why.join(', '));
  });
  return {n, bad};
};

(async () => {
  const b = await chromium.launch();
  const ctx = await b.newContext({viewport: {width: cfg.width || 1440, height: 1000}, colorScheme: 'dark', ignoreHTTPSErrors: true});
  const p = await ctx.newPage();
  const errors = [];
  p.on('pageerror', (e) => errors.push(String(e).slice(0, 300)));
  p.setDefaultTimeout(30000);
  const look = async (where, shot) => {
    await wait(700);
    const r = await p.evaluate(probe, where);
    out.seen += r.n;
    r.bad.forEach((x) => ok(false, x));
    out.checked++;
    if (cfg.shots && shot) await p.screenshot({path: cfg.shots + '/' + shot.replace(/[^a-z0-9-]+/gi, '_') + '.png', fullPage: true});
  };
  try {
    if (cfg.kind === 'gw') {
      await p.goto(cfg.base + '/', {waitUntil: 'domcontentloaded'});
      if (cfg.password) {
        await p.waitForSelector('input[type=password]');
        await p.fill('input[type=password]', cfg.password);
        await p.keyboard.press('Enter');
        await p.waitForFunction(() => !document.querySelector('input[type=password]'), null, {timeout: 20000});
      }
      await p.waitForSelector('#nav a', {timeout: 20000});
      const hrefs = await p.evaluate(() => Array.from(document.querySelectorAll('#nav a')).map((a) => a.getAttribute('href')));
      for (const h of hrefs) {
        await p.evaluate((h) => { const v = document.getElementById('view'); if (v.firstElementChild) v.firstElementChild.dataset.gapOld = '1'; location.hash = h; }, h);
        // the page drawn and settled: the old one gone, then its content the same twice in a row
        await p.waitForFunction(() => !document.querySelector('#view [data-gap-old]'), null, {timeout: 15000}).catch(() => {});
        let last = -1;
        for (let i = 0; i < 40; i++) {
          await wait(400);
          const n = await p.evaluate(() => document.getElementById('view').innerHTML.length);
          if (n === last && n > 200) break;
          last = n;
        }
        await look(cfg.label + ' ' + h, cfg.label + h);
      }
    } else {
      await p.goto(cfg.base + '/');
      await p.evaluate(async (pw) => fetch('?api=login', {method: 'POST', credentials: 'same-origin',
        headers: {'Content-Type': 'application/json'}, body: JSON.stringify({name: 'owner', password: pw})}), cfg.password);
      await p.goto(cfg.base + '/?r=1');
      await p.waitForFunction(() => window.STATE && STATE.status, null, {timeout: 20000});
      await wait(800);
      const tabs = await p.evaluate(() => Array.from(document.querySelectorAll('[role=tab][data-tab]')).filter((x) => !x.hidden).map((x) => x.dataset.tab));
      for (const t of tabs) {
        if (t === 'control') continue;
        await p.evaluate((t) => showTab(t), t);
        await look('tab ' + t, 'tab-' + t);
      }
      await p.evaluate(() => showTab('control'));
      const secs = await p.evaluate(() => Array.from(document.querySelectorAll('#control-nav button[data-sec]')).map((x) => x.dataset.sec));
      for (const s of secs) {
        await p.evaluate((s) => showControlSection(s), s);
        await look('Settings ' + s, 'set-' + s);
      }
      await p.evaluate(() => showControlSection('dev-devices'));
      await p.waitForFunction(() => document.querySelectorAll('#esp-host .esp-gwt').length >= 1, null, {timeout: 20000});
      for (const gw of cfg.gws || []) {
        await p.evaluate((g) => espGwOpen(g), gw);
        await p.waitForFunction(() => document.querySelector('#esp-sheet .esp-sh-nav button'), null, {timeout: 20000});
        const navs = await p.evaluate(() => Array.from(document.querySelectorAll('#esp-sheet .esp-sh-nav button')).map((x) => x.dataset.sec));
        for (const s of navs) {
          await p.evaluate((s) => espSheetSec(s), s);
          await look('gateway ' + gw + ' ' + s, 'gw-' + gw + '-' + s);
        }
        await p.evaluate(() => { const x = document.querySelector('#esp-sheet .esp-sh-x'); if (x) x.click(); });
        await wait(300);
      }
    }
  } catch (e) {
    ok(false, 'the walk: ' + String(e).slice(0, 400));
  }
  ok(!errors.length, 'page errors: ' + errors.join(' | '));
  await b.close();
  console.log(JSON.stringify(out));
})();
