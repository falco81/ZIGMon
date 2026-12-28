// The page half of test/review5940_gw_pairing.py. Prints one JSON line: {bad: [...], checked: n}.
const { chromium } = require('playwright');
const cfg = JSON.parse(process.env.H_CFG);
const out = {bad: [], checked: 0};
const ok = (cond, what) => { out.checked++; if (!cond) out.bad.push(what); return cond; };

(async () => {
  const b = await chromium.launch();
  try {
    // 1. the pairing code: highlighted, a click copies it; ZIGMon takes it: "Paired" without a reload
    const origin = 'http://127.0.0.1:' + cfg.pair;
    const ctx = await b.newContext({viewport: {width: 1280, height: 800}});
    await ctx.grantPermissions(['clipboard-read', 'clipboard-write'], {origin});
    const p = await ctx.newPage();
    const errors = [];
    p.on('pageerror', (e) => errors.push(String(e).slice(0, 300)));
    await p.goto(origin + '/#/zigmon');
    await p.waitForSelector('#view .card', {timeout: 15000});
    await p.evaluate(() => { window.__noReload = 1; });
    const btn = await p.$('#view button.code-copy');
    ok(btn, 'the pairing code is a button');
    if (btn) {
      const look = await btn.evaluate((e) => { const s = getComputedStyle(e); return {txt: e.textContent, bg: s.backgroundColor, cur: s.cursor}; });
      ok(/482913/.test(look.txt) && look.cur === 'pointer' && look.bg !== 'rgba(0, 0, 0, 0)', 'the code highlighted: ' + JSON.stringify(look));
      await btn.click();
      await p.waitForTimeout(400);
      const clip = await p.evaluate(() => navigator.clipboard.readText().catch((e) => 'ERR ' + e));
      ok(clip === '482913', 'the click copied the code: ' + clip);
    }
    let paired = false;
    for (let i = 0; i < 40 && !paired; i++) {
      await p.waitForTimeout(500);
      paired = await p.evaluate(() => /Paired/.test((document.querySelector('#view') || {}).textContent || '') && !document.querySelector('#view button.code-copy, #view .code'));
    }
    ok(paired, 'the page shows Paired by itself once ZIGMon took the code');
    ok(await p.evaluate(() => window.__noReload === 1), 'without a reload');
    ok(!errors.length, 'page errors: ' + errors.join(' | '));
    await ctx.close();

    // 2. a restart whose first request hangs: the page reloads by itself when the gateway is back
    const o2 = 'http://127.0.0.1:' + cfg.app;
    const c2 = await b.newContext({viewport: {width: 1280, height: 800}});
    const q = await c2.newPage();
    await q.goto(o2 + '/#/firmware');
    await q.waitForSelector('#view .card', {timeout: 15000});
    await q.evaluate(async () => { await fetch('/api/__test/reboot', {method: 'POST', headers: {'Content-Type': 'application/json'}, body: JSON.stringify({secs: 14, hang: true, after: 6})}); });
    await q.reload();
    const waiting = await q.waitForSelector('#view .fw-reboot', {timeout: 8000}).then(() => true, () => false);
    ok(waiting, 'the firmware page waits for the restart: ' + (waiting ? '' : await q.evaluate(() => location.hash + ' ' + ((document.querySelector('#view') || {}).textContent || '').slice(0, 200))));
    await q.evaluate(() => { window.__before = 1; });
    let reloaded = false;
    for (let i = 0; i < 60 && !reloaded; i++) {
      await q.waitForTimeout(500);
      reloaded = await q.evaluate(() => window.__before !== 1).catch(() => false);
    }
    ok(reloaded, 'the page reloaded by itself after the restart (within 30 s)');
    await c2.close();
  } catch (e) {
    out.bad.push('the run: ' + String(e).slice(0, 400));
  } finally {
    await b.close();
    console.log(JSON.stringify(out));
  }
})();
