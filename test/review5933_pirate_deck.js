// The page half of test/review5933_pirate_deck.py: the gateway's Deck module page draws the layout from ZIGMon - its
// revision, the page with its tiles, "shows only" on a reading - on a desktop and a phone. One JSON line: {bad, checked}.
const { chromium } = require('playwright');
const fs = require('fs');
const cfg = JSON.parse(process.env.H_CFG);
const out = {bad: [], checked: 0};
const ok = (cond, what) => { out.checked++; if (!cond) out.bad.push(what); return cond; };
fs.mkdirSync(cfg.shots, {recursive: true});

(async () => {
  const b = await chromium.launch();
  for (const vw of [[1440, 1000, 'desktop'], [390, 860, 'phone']]) {
    const p = await (await b.newContext({viewport: {width: vw[0], height: vw[1]}, ignoreHTTPSErrors: true})).newPage();
    const errors = [];
    p.on('pageerror', (e) => errors.push(String(e).slice(0, 300)));
    const W = vw[2] + ': ';
    try {
      await p.goto(cfg.base + '/', {waitUntil: 'domcontentloaded'});
      await p.waitForSelector('input[type=password]');
      await p.fill('input[type=password]', cfg.password);
      await p.keyboard.press('Enter');
      await p.waitForFunction(() => !document.querySelector('input[type=password]'), null, {timeout: 20000});
      await p.evaluate(() => { location.hash = '#/m/deck'; });
      await p.waitForSelector('.dk-tile', {timeout: 20000});
      const s = await p.evaluate(() => ({
        tiles: Array.from(document.querySelectorAll('.dk-tile')).map((t) => [t.querySelector('.dk-label').textContent, t.classList.contains('ro'),
          (t.querySelector('.dk-tag') || {}).textContent || '']),
        head: (document.querySelector('.dk-head') || {}).innerText || '',
        where: (document.querySelector('.dk-where') || {}).textContent || '',
        wide: document.documentElement.scrollWidth > window.innerWidth + 1,
      }));
      // the last layout: one page, the reading alone (rev 10)
      ok(s.tiles.length === 1, W + 'one tile: ' + JSON.stringify(s.tiles));
      const rd = s.tiles.find((t) => t[0] === 'Shed temperature');
      ok(rd && rd[1] && /shows only/.test(rd[2]), W + 'the reading shows only: ' + JSON.stringify(rd));
      ok(/Revision\s*10/.test(s.head) && /Tiles that run\s*0/.test(s.head), W + 'the revision and the counts: ' + s.head);
      ok(/Pirate Audio/.test(s.where) && /X next/.test(s.where), W + 'which screen shows it, how: ' + s.where);
      ok(!s.wide, W + 'nothing wider than the window');
      ok(!errors.length, W + 'no page error: ' + JSON.stringify(errors));
      await p.screenshot({path: cfg.shots + '/deck-' + vw[2] + '.png', fullPage: true});
    } catch (e) {
      ok(false, W + String(e).slice(0, 400));
    }
  }
  await b.close();
  console.log(JSON.stringify(out));
})();
