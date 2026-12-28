// The page half of test/review5932_input_styles.py: every text box, number box, list box and text area that shows - on
// every tab, every Settings section, every section of a gateway's sheet (a Raspberry Pi and an ESP32-S3) and the deck's
// tile picker - is drawn in the app's own style, never the browser's bare default (a grey bevelled box in a small font:
// the deck's "Page 1" and the picker's "Find an item" were). The Display section (pscreens) is left out here: its editor
// has its own test. Prints {bad, said, checked, seen}.
const { chromium } = require('playwright');
const fs = require('fs');
const cfg = JSON.parse(process.env.H_CFG);
const out = {bad: [], said: [], checked: 0, seen: 0};
const ok = (cond, what) => { out.checked++; if (!cond) out.bad.push(what); return cond; };
const wait = (ms) => new Promise((r) => setTimeout(r, ms));
if (cfg.shots) fs.mkdirSync(cfg.shots, {recursive: true});

// the boxes that show, and those in the browser's default look
const probe = (where) => {
  const SKIP = ['checkbox', 'radio', 'range', 'hidden', 'file', 'color', 'button', 'submit', 'reset', 'image'];
  const bare = [];
  let n = 0;
  document.querySelectorAll('input, select, textarea').forEach((e) => {
    if (e.tagName === 'INPUT' && SKIP.indexOf((e.type || 'text').toLowerCase()) >= 0) return;
    if (e.closest('[hidden]') || e.closest('.esp-sh-sec[data-sec="pscreens"]')) return;
    const r = e.getBoundingClientRect();
    if (r.width < 2 || r.height < 2) return;
    const cs = getComputedStyle(e);
    if (cs.visibility === 'hidden' || cs.display === 'none' || +cs.opacity === 0) return;
    n++;
    const why = [];
    const bs = cs.borderTopStyle;
    if (bs === 'inset' || bs === 'outset') why.push('bevelled border (' + bs + ')');
    if (parseFloat(cs.fontSize) < 12) why.push('font ' + cs.fontSize);
    if (bs !== 'none' && parseFloat(cs.borderTopWidth) > 0 && cs.borderTopLeftRadius === '0px' && cs.borderBottomRightRadius === '0px')
      why.push('square corners');
    const bg = cs.backgroundColor;
    if (['rgb(255, 255, 255)', 'rgb(59, 59, 59)', 'rgb(240, 240, 240)', 'rgb(239, 239, 239)', 'rgb(118, 118, 118)'].indexOf(bg) >= 0)
      why.push('the browser\'s background ' + bg);
    if (why.length) {
      const host = e.closest('[data-sec], [id]');
      bare.push(where + ': <' + e.tagName.toLowerCase() + (e.type ? ' type=' + e.type : '') + (e.className ? ' class="' + e.className + '"' : '')
        + (e.placeholder ? ' placeholder="' + e.placeholder + '"' : '') + (e.dataset.k ? ' data-k=' + e.dataset.k : '')
        + '> in ' + (host ? (host.id ? '#' + host.id : '[data-sec=' + host.dataset.sec + ']') : '?') + ' - ' + why.join(', '));
    }
  });
  return {n, bare};
};

(async () => {
  const b = await chromium.launch();
  const ctx = await b.newContext({viewport: {width: 1440, height: 1000}, deviceScaleFactor: cfg.shots ? 2 : 1});
  const p = await ctx.newPage();
  const errors = [];
  p.on('pageerror', (e) => errors.push(String(e).slice(0, 300)));
  p.setDefaultTimeout(30000);
  const look = async (where) => {
    await wait(350);
    const r = await p.evaluate(probe, where);
    out.seen += r.n;
    r.bare.forEach((x) => ok(false, x));
    out.checked++;
  };
  try {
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
      await look('tab ' + t);
    }
    await p.evaluate(() => showTab('control'));
    const secs = await p.evaluate(() => Array.from(document.querySelectorAll('#control-nav button[data-sec]')).map((x) => x.dataset.sec));
    for (const s of secs) {
      await p.evaluate((s) => showControlSection(s), s);
      await look('Settings ' + s);
    }
    await p.evaluate(() => showControlSection('dev-devices'));
    await p.waitForFunction(() => document.querySelectorAll('#esp-host .esp-gwt').length >= 2, null, {timeout: 20000});
    for (const gw of cfg.gws) {
      await p.evaluate((g) => espGwOpen(g), gw);
      await p.waitForFunction(() => document.querySelector('#esp-sheet .esp-sh-nav button'), null, {timeout: 20000});
      const navs = await p.evaluate(() => Array.from(document.querySelectorAll('#esp-sheet .esp-sh-nav button')).map((x) => x.dataset.sec));
      for (const s of navs) {
        if (s === 'pscreens') continue;            // its own editor, its own test
        await p.evaluate((s) => espSheetSec(s), s);
        await wait(500);
        if (s === 'deck') {
          await p.waitForFunction(() => document.querySelector('#esp-sheet .esp-deck-bar'), null, {timeout: 20000});
          await p.evaluate(() => { const a = Array.from(document.querySelectorAll('#esp-sheet .esp-deck-bar button')).filter((x) => /Add a page/.test(x.textContent))[0]; if (a && !document.querySelector('#esp-sheet .esp-deck-page')) a.click(); });
          await look('gateway ' + gw + ' deck');
          if (cfg.shots && gw === cfg.pi) await p.screenshot({path: cfg.shots + '/deck.png'});
          const words = await p.evaluate(() => (document.querySelector('#esp-sheet .esp-sh-sec[data-sec="deck"]') || {}).textContent || '');
          if (gw === cfg.pi) ok(!/Core2/.test(words) && /Pirate Audio/.test(words), 'a Pi\'s deck names its own screen: ' + words.slice(0, 160));
          // (5.93.3) how the HAT's buttons run the tiles, under the grid
          const how = await p.evaluate(() => { const x = document.querySelector('#esp-sheet .esp-deck-how'); return x ? {keys: x.querySelectorAll('kbd').length, t: x.textContent} : null; });
          if (gw === cfg.pi) ok(how && how.keys >= 4 && /X held/.test(how.t) && /shows only/.test(how.t), 'the Pi\'s deck says how its buttons run it: ' + JSON.stringify(how));
          else ok(how && !how.keys && /Tap a tile/.test(how.t), 'a Core2\'s deck: tap: ' + JSON.stringify(how));
          await p.evaluate(() => document.querySelector('#esp-sheet .esp-deck-tile').click());
          // (5.93.6) a tile opens the tile editor (search, looks, colour, name)
          await p.waitForFunction(() => document.querySelector('#zmodal .esp-deck-ed, #zmodal .esp-deck-pick'), null, {timeout: 10000});
          await look('gateway ' + gw + ' deck tile picker');
          const pick = await p.evaluate(() => {
            const m = document.querySelector('#zmodal .esp-deck-ed, #zmodal .esp-deck-pick');
            const q = m.querySelector('.qs input') || m.querySelector('input');
            const li = Array.from(m.querySelectorAll('.esp-deck-li')).slice(0, 6).map((x) => x.getBoundingClientRect());
            // each row whole: none squeezed under the next (the list's rows shrank into each other)
            const apart = li.every((r, i) => i === 0 || r.top >= li[i - 1].bottom - 0.5) && li.every((r) => r.height >= 36);
            return {qs: !!q.closest('.qs'), rows: m.querySelectorAll('.esp-deck-li').length, apart};
          });
          ok(pick.qs && pick.rows > 0 && pick.apart, 'the tile picker filters with the shared query search: ' + JSON.stringify(pick));
          if (cfg.shots && gw === cfg.pi) await p.screenshot({path: cfg.shots + '/tile-picker.png'});
          await p.evaluate(() => closeZModal());
          await wait(300);
        } else {
          await look('gateway ' + gw + ' ' + s);
        }
      }
      await p.evaluate(() => { const x = document.querySelector('#esp-sheet .esp-sh-x'); if (x) x.click(); });
      await wait(300);
    }
    ok(out.seen > 40, 'too few boxes looked at: ' + out.seen);
  } catch (e) {
    ok(false, 'the walk: ' + String(e).slice(0, 400));
  }
  ok(!errors.length, 'page errors: ' + errors.join(' | '));
  await b.close();
  console.log(JSON.stringify(out));
})();
