// The page half of test/review565_efr32_variants.py: the Zigbee router's builds on the gateway's EFR32 page. Against
// webmock's efr32-router (the standard build installed) and efr32-router-64 (ZIGMon's 64-children build installed), both
// with the signed release pinning the two: the image named with its build, the firmware card's pin of the installed build
// (the other listed apart, never offered as its update), Install again… / Switch… offering the build (the installed one
// marked), and the mode_set request naming the chosen variant. Prints one JSON line: {bad, said, checked}.
const { chromium } = require('playwright');
const cfg = JSON.parse(process.env.H_CFG);
const out = {bad: [], said: [], checked: 0};
const ok = (cond, what) => { out.checked++; if (!cond) out.bad.push(what); return cond; };

async function page(b, port, vw) {
  const ctx = await b.newContext({viewport: {width: vw[0], height: vw[1]}, colorScheme: 'dark'});
  const p = await ctx.newPage();
  p.errors = [];
  p.posts = [];
  p.on('pageerror', (e) => p.errors.push(String(e).slice(0, 300)));
  p.on('request', (r) => { if (r.url().endsWith('/m/efr32radio/x/mode_set')) p.posts.push(JSON.parse(r.postData() || '{}')); });
  p.setDefaultTimeout(20000);
  await p.goto('http://127.0.0.1:' + port + '/#/m/efr32radio');
  await p.waitForSelector('.efr-mode .efr-tile', {timeout: 20000});
  await p.waitForTimeout(1800);
  return p;
}
// the router tile's button (Install again… when it is the mode)
async function openRouter(p) {
  const tiles = await p.$$('.efr-mode .efr-tile');
  for (const t of tiles) {
    if (/Zigbee router/.test(await t.innerText())) { await (await t.$('button')).click(); break; }
  }
  await p.waitForSelector('#sheet:not([hidden]) .panel');
}
const sheet = (p) => p.evaluate(() => {
  const s = document.querySelector('#sheet .panel');
  const box = s.querySelector('.efr-variants');
  return {text: s.innerText, shown: !!box && !box.hidden,
          builds: box ? Array.from(box.querySelectorAll('button')).map((b) => [b.innerText.replace(/\s+/g, ' ').trim(), b.classList.contains('on')]) : []};   // (1.3.2) two lines: the build, its detail
});
async function pick(p, re) {
  for (const b of await p.$$('#sheet .efr-variants button')) if (re.test(await b.textContent())) { await b.click(); return true; }
  return false;
}
async function go(p) {
  await p.fill('#sheet input[aria-label="Type REPLACE"]', 'REPLACE');
  await p.click('#sheet button.primary');
  await p.waitForTimeout(700);
}

(async () => {
  const b = await chromium.launch();
  for (const vw of [[1440, 1300, 'desktop'], [390, 1500, 'phone']]) {
    const W = vw[2] + ': ';
    try {
      // the standard build installed
      let p = await page(b, cfg.ports[vw[2] + '/router'], vw);
      // (1.3.1) the router's pins under Images from GitHub, one row each (standard first)
      let t = await p.evaluate(() => ({mode: document.querySelector('.efr-mode').innerText, fw: document.querySelector('.efr-fw').innerText,
        items: Array.from(document.querySelectorAll('.efr-fw-gh .fw-item[data-mode="zigbee_router"]')).map((x) => [x.dataset.variant, x.innerText])}));
      ok(/EmberZNet router 8\.0\.3\.0/.test(t.mode) && !/64 children/.test(t.mode), W + 'standard: the image named: ' + t.mode.slice(0, 300));
      ok(t.items.length === 2 && t.items[0][0] === '' && /Installed/.test(t.items[0][1]) && t.items[1][0] === '64children' &&
         /64 children/.test(t.items[1][1]) && /Other build/.test(t.items[1][1]) && !/Update/.test(t.items[1][1]),
         W + 'standard: the router\'s pins: ' + JSON.stringify(t.items));
      // the coordinator: one pin, no choice
      const tiles = await p.$$('.efr-mode .efr-tile');
      for (const x of tiles) if (/coordinator/.test(await x.innerText())) { await (await x.$('button')).click(); break; }
      await p.waitForSelector('#sheet:not([hidden]) .panel');
      ok(!(await sheet(p)).shown, W + 'the coordinator: a build choice with one pin');
      await p.keyboard.press('Escape');
      await openRouter(p);
      let s = await sheet(p);
      ok(s.shown && s.builds.length === 2, W + 'standard: Install again… offers the builds: ' + JSON.stringify(s.builds));
      ok(s.builds[0] && /^Standard 6 end-device children · installed$/.test(s.builds[0][0]) && s.builds[0][1], W + 'standard: the installed build marked and chosen: ' + JSON.stringify(s.builds));
      ok(s.builds[1] && /^64 children ZIGMon build$/.test(s.builds[1][0]) && !s.builds[1][1], W + 'standard: the 64-children build offered: ' + JSON.stringify(s.builds));
      ok(await pick(p, /64 children/), W + 'the 64-children button');
      s = await sheet(p);
      ok(/slzb06Mg26_zigbee_router_64children_8\.0\.3\.0_115200\.gbl/.test(s.text), W + 'the chosen build\'s file said: ' + s.text.slice(0, 400));
      // Upload: no build choice
      for (const x of await p.$$('#sheet .tabs.seg button')) if (/Upload/.test(await x.textContent())) await x.click();
      ok(!(await sheet(p)).shown, W + 'the builds shown for an upload');
      for (const x of await p.$$('#sheet .tabs.seg button')) if (/From GitHub/.test(await x.textContent())) await x.click();
      ok((await sheet(p)).shown, W + 'the builds back for GitHub');
      await go(p);
      ok(p.posts.length === 1 && p.posts[0].variant === '64children' && p.posts[0].source === 'github' && p.posts[0].mode === 'zigbee_router',
         W + 'the switch asked for the 64-children build: ' + JSON.stringify(p.posts));
      ok(!p.errors.length, W + 'page errors: ' + p.errors.join(' | '));
      await p.context().close();

      // ZIGMon's 64-children build installed
      p = await page(b, cfg.ports[vw[2] + '/router64'], vw);
      t = await p.evaluate(() => ({mode: document.querySelector('.efr-mode').innerText,
        items: Array.from(document.querySelectorAll('.efr-fw-gh .fw-item[data-mode="zigbee_router"]')).map((x) => [x.dataset.variant, x.innerText])}));
      ok(/EmberZNet router 8\.0\.3\.0 \(64 children\)/.test(t.mode), W + '64: the image named with its build: ' + t.mode.slice(0, 300));
      ok(t.items.length === 2 && t.items[1][0] === '64children' && /Installed/.test(t.items[1][1]) && t.items[0][0] === '' && /Other build/.test(t.items[0][1]) &&
         !/Update/.test(t.items[0][1]), W + '64: its own pin Installed, the standard one another build (no update offer): ' + JSON.stringify(t.items));
      await openRouter(p);
      s = await sheet(p);
      ok(s.builds.length === 2 && s.builds[1][1] && /64 children ZIGMon build · installed/.test(s.builds[1][0]) && !s.builds[0][1],
         W + '64: the installed build marked and chosen: ' + JSON.stringify(s.builds));
      ok(await pick(p, /Standard/), W + 'the standard button');
      await go(p);
      ok(p.posts.length === 1 && !('variant' in p.posts[0]) && p.posts[0].source === 'github', W + '64: back to the standard build: ' + JSON.stringify(p.posts));
      ok(!p.errors.length, W + 'page errors: ' + p.errors.join(' | '));
      await p.context().close();
    } catch (e) {
      ok(false, W + 'threw: ' + String(e).slice(0, 400));
    }
  }
  await b.close();
  console.log(JSON.stringify(out));
})();
