// The page half of test/review5633_efr32_dupoffer_ui.py: the EFR32 radio page's "Images from ZIGMon" when ZIGMon offers the
// very image built into the gateway firmware (the same SHA-256, any letter case): ONE row with both badges ("Built in" and
// "From ZIGMon") and the built-in row's action, not the same image twice; a newer offer stays a row of its own; and with no
// such duplicate ("efr32") the rows are as before. Prints {bad, said, checked}.
const { chromium } = require('playwright');
const fs = require('fs');
const cfg = JSON.parse(process.env.H_CFG);
const out = {bad: [], said: [], checked: 0};
const ok = (cond, what) => { out.checked++; if (!cond) out.bad.push(what); return cond; };
fs.mkdirSync(cfg.shots, {recursive: true});
const rows = () => Array.from(document.querySelectorAll('.efr-fw-zig .fw-item')).map((x) => ({
  src: x.dataset.src, title: (x.querySelector('.t') || {}).textContent || '',
  badges: Array.from(x.querySelectorAll('.badge')).map((b) => b.textContent),
  btn: Array.from(x.querySelectorAll(':scope > button')).map((b) => b.textContent.trim()), text: x.innerText}));
(async () => {
  const b = await chromium.launch();
  try {
    for (const vw of [[1440, 1100, 'desktop'], [390, 1200, 'phone']]) {
      const ctx = await b.newContext({viewport: {width: vw[0], height: vw[1]}, colorScheme: 'dark', deviceScaleFactor: vw[2] === 'phone' ? 2 : 1});
      const p = await ctx.newPage();
      const errors = [];
      p.on('pageerror', (e) => errors.push(String(e).slice(0, 300)));
      const W = vw[2] + ': ';
      await p.goto('http://127.0.0.1:' + cfg.ports['efr32-dupoffer'] + '/#/m/efr32radio');
      await p.waitForSelector('.efr-fw-zig .fw-item', {timeout: 20000});
      await p.waitForTimeout(1500);
      const r = await p.evaluate(rows);
      const same = r.filter((x) => /^ZIGMon radio 1\.0\.1$/.test(x.title));
      ok(same.length === 1, W + 'the built-in image once: ' + JSON.stringify(r.map((x) => [x.title, x.badges])));
      ok(same[0] && same[0].src === 'builtin' && same[0].badges.indexOf('Built in') >= 0 && same[0].badges.indexOf('From ZIGMon') >= 0
        && same[0].badges.indexOf('Installed') >= 0, W + 'with both sources: ' + JSON.stringify(same[0]));
      ok(same[0] && same[0].btn.length === 1 && same[0].btn[0] === 'Install again', W + 'the built-in action: ' + JSON.stringify(same[0] && same[0].btn));
      ok(same[0] && /ZIGMon offers the same image/.test(same[0].text), W + 'says so');
      ok(r.some((x) => /^ZIGMon radio 1\.0\.2$/.test(x.title) && x.src === 'zigmon' && x.btn[0] === 'Install'), W + 'the newer offer stays: ' + JSON.stringify(r.map((x) => x.title)));
      ok(!await p.evaluate(() => document.documentElement.scrollWidth > innerWidth + 1), W + 'nothing wider than the window');
      const card = await p.$('.efr-fw-zig');
      await card.screenshot({path: cfg.shots + '/gw-efr32-images-dedup-' + vw[2] + '.png'});
      // no duplicate: as before (1.0.1 built in, 1.0.2 and 1.0.0 offered)
      await p.goto('http://127.0.0.1:' + cfg.ports['efr32'] + '/#/m/efr32radio');
      await p.waitForSelector('.efr-fw-zig .fw-item', {timeout: 20000});
      await p.waitForTimeout(1500);
      const r2 = await p.evaluate(rows);
      ok(r2.length === 3 && r2[0].src === 'builtin' && r2[0].badges.indexOf('From ZIGMon') < 0, W + 'no duplicate: as before: ' + JSON.stringify(r2.map((x) => [x.title, x.badges])));
      ok(!errors.length, W + 'page errors: ' + errors.join(' | '));
      await ctx.close();
    }
  } catch (e) {
    out.bad.push('the run: ' + String(e).slice(0, 500));
  } finally {
    await b.close();
  }
  console.log(JSON.stringify(out));
})();
