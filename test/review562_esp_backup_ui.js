// The page half of test/review562_esp_backup.py: Settings - Devices - Device backups with ESP32 gateways
// listed - their rows (the kind, the status, Back up / Restore... / download, "Restore by itself"), the
// counters, the Replace dialog - at a desktop's width and a phone's, a screenshot of each into cfg.shots.
// Prints one JSON line: {bad: [...], said: [...], checked: n}.
const { chromium } = require('playwright');
const fs = require('fs');
const cfg = JSON.parse(process.env.H_CFG);
const out = {bad: [], said: [], checked: 0};
const ok = (cond, what) => { out.checked++; if (!cond) out.bad.push(what); return cond; };
fs.mkdirSync(cfg.shots, {recursive: true});
setTimeout(() => { out.bad.push('the page script took over 5 minutes'); console.log(JSON.stringify(out)); process.exit(0); }, 300000).unref();
(async () => {
  const b = await chromium.launch();
  for (const vw of [[1400, 1300, 'desktop'], [390, 2200, 'phone']]) {
    const ctx = await b.newContext({viewport: {width: vw[0], height: vw[1]}, colorScheme: 'dark'});
    await ctx.addCookies([{name: 'zigmon_session', value: cfg.s, url: cfg.base + '/'}]);
    const p = await ctx.newPage();
    const errors = [];
    p.on('pageerror', e => errors.push(String(e).slice(0, 300)));
    p.setDefaultTimeout(20000);
    const W = vw[2] + ': ';
    await p.goto(cfg.base + '/#control/dev-backups');
    await p.waitForTimeout(1500);
    try { await p.evaluate(() => showControlSection('dev-backups')); } catch (e) {}
    await p.waitForSelector('#sbk-list .sbk-dev[data-box="' + cfg.gws[0] + '"]', {timeout: 20000});
    await p.waitForTimeout(500);
    const rows = await p.evaluate(gws => gws.map(g => {
      const r = document.querySelector('#sbk-list .sbk-dev[data-box="' + g + '"]');
      if (!r) return null;
      return {text: r.textContent, auto: !!r.querySelector('.sbk-auto input'), buttons: Array.from(r.querySelectorAll('button')).map(x => x.textContent.trim()),
              over: r.scrollWidth > r.clientWidth + 1};
    }), cfg.gws);
    const a = rows[0] || {}, h = rows[1] || {};
    ok(/ESP32 gateway/.test(a.text || '') && /up to date|differs|came back empty/.test(a.text || '') && a.auto, W + 'the new board\'s row: ' + JSON.stringify(a));
    ok(/never backed up/.test(h.text || ''), W + 'the hall board never backed up: ' + JSON.stringify(h));
    ok((a.buttons || []).some(x => /Back up/.test(x)) && (a.buttons || []).some(x => /Restore/.test(x)), W + 'its buttons: ' + JSON.stringify(a.buttons));
    ok(!a.over && !h.over, W + 'a row sticks out');
    const wide = await p.evaluate(() => document.documentElement.scrollWidth <= window.innerWidth + 1);
    ok(wide, W + 'the page scrolls sideways');
    const lede = await p.evaluate(() => (document.querySelector('.sbk-lede') || {}).textContent || '');
    ok(/ESP32 gateway/.test(lede), W + 'the words say nothing of the gateways');
    const host = await p.$('#sbk-host');
    if (host) await host.screenshot({path: cfg.shots + '/' + vw[2] + '-device-backups.png'});
    if (vw[2] === 'desktop') {
      await p.click('#sbk-list .sbk-dev[data-box="' + cfg.gws[0] + '"] button:has-text("Restore")');
      await p.waitForSelector('#zmodal:not([hidden]) .sbk-backups', {timeout: 8000});
      const replace = await p.$('#zmodal .sbk-backups button[aria-label^="Replace gateway"]');
      ok(!!replace, W + 'no Replace in the backups list: ' + (await p.evaluate(() => (document.querySelector('#zmodal-body') || {}).innerHTML || '')).slice(0, 1500));
      if (replace) {
        await replace.click();
        await p.waitForSelector('#sbk-replace-to', {timeout: 5000});
        const opts = await p.evaluate(() => Array.from(document.querySelectorAll('#sbk-replace-to option')).map(o => o.textContent));
        ok(opts.length >= 1, W + 'the Replace dialog lists no gateway');
        await p.screenshot({path: cfg.shots + '/desktop-replace-dialog.png'});
      }
    }
    ok(errors.length === 0, W + 'page errors: ' + errors.join(' | '));
    await ctx.close();
  }
  await b.close();
  console.log(JSON.stringify(out));
})().catch(e => { out.bad.push('the script: ' + String(e).slice(0, 400)); console.log(JSON.stringify(out)); });
