// The page half of test/review5952_busy_buttons.py: every visible button of a few pages put busy, its box and its
// text's place measured before and after - nothing may move. Prints {bad, checked}.
const { chromium } = require('playwright');
const fs = require('fs');
const cfg = JSON.parse(process.env.H_CFG);
const out = {bad: [], checked: 0};
const ok = (cond, what) => { out.checked++; if (!cond) out.bad.push(what); return cond; };
fs.mkdirSync(cfg.shots, {recursive: true});
(async () => {
  const b = await chromium.launch();
  const ctx = await b.newContext({viewport: {width: 1440, height: 1000}});
  const p = await ctx.newPage();
  const errors = [];
  p.on('pageerror', (e) => errors.push(String(e).slice(0, 300)));
  for (const hash of ['#/', '#/wifi', '#/net', '#/system', '#/m/tuyalock', '#/m/yeelock']) {
    try {
      await p.goto(cfg.base + '/' + hash, {waitUntil: 'domcontentloaded'});
      await p.waitForSelector('#app main button, main button, .page button', {timeout: 15000}).catch(() => {});
      await new Promise((r) => setTimeout(r, 1200));
      const r = await p.evaluate(() => {
        const moved = [];
        let n = 0;
        const rect = (el) => { const x = el.getBoundingClientRect(); return [Math.round(x.left), Math.round(x.top), Math.round(x.width), Math.round(x.height)]; };
        const textRect = (btn) => {
          const w = document.createTreeWalker(btn, NodeFilter.SHOW_TEXT, {acceptNode: (t) => t.textContent.trim() ? NodeFilter.FILTER_ACCEPT : NodeFilter.FILTER_REJECT});
          const t = w.nextNode(); if (!t) return null;
          const rg = document.createRange(); rg.selectNodeContents(t); const x = rg.getBoundingClientRect();
          return [Math.round(x.left), Math.round(x.top)];
        };
        for (const btn of document.querySelectorAll('main button, #app button')) {
          if (!btn.offsetParent || btn.classList.contains('busy')) continue;
          const a = rect(btn), at = textRect(btn);
          btn.classList.add('busy');
          const z = rect(btn), zt = textRect(btn);
          btn.classList.remove('busy');
          n++;
          if (a.join() !== z.join() || JSON.stringify(at) !== JSON.stringify(zt))
            moved.push((btn.textContent || btn.getAttribute('aria-label') || '?').trim().slice(0, 30) + ' ' + a + ' -> ' + z + ' text ' + at + ' -> ' + zt);
        }
        return {n, moved: moved.slice(0, 6)};
      });
      ok(r.n > 0, hash + ': buttons measured: ' + r.n);
      ok(!r.moved.length, hash + ': a busy button moved: ' + r.moved.join(' | '));
    } catch (e) {
      out.bad.push(hash + ': the run: ' + String(e).slice(0, 300));
    }
  }
  ok(!errors.length, 'page errors: ' + JSON.stringify(errors));
  await b.close();
  console.log(JSON.stringify(out));
})();
