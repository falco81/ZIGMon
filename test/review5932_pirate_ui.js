// The page half of test/review5932_pirate_ui.py: the Pirate Audio module page (gateway 1.15.1) on the Raspberry Pi
// program - the sliders try their value on the display while dragged (x/preview) and save when let go; the four
// orientations as pictures, the screens as thumbnails (shown, hidden, reordered by the arrows and by dragging), the night
// as 24 hours with two handles. Desktop and phone; screenshots into cfg.shots. One JSON line: {bad, said, checked}.
const { chromium } = require('playwright');
const fs = require('fs');
const cfg = JSON.parse(process.env.H_CFG);
const out = {bad: [], said: [], checked: 0};
const ok = (cond, what) => { out.checked++; if (!cond) out.bad.push(what); return cond; };
const wait = (ms) => new Promise((r) => setTimeout(r, ms));
fs.mkdirSync(cfg.shots, {recursive: true});

const look = () => {
  const r = document.querySelector('.pa-set');
  if (!r) return null;
  const shots = Array.from(r.querySelectorAll('.pa-scr canvas')).map((c) => {
    const d = c.getContext('2d').getImageData(0, 0, c.width, c.height).data;
    const seen = new Set();
    for (let i = 0; i < d.length; i += 64) seen.add((d[i] >> 4) + ',' + (d[i + 1] >> 4) + ',' + (d[i + 2] >> 4));
    return seen.size;
  });
  return {
    sliders: Array.from(r.querySelectorAll('input.pa-range')).map((x) => x.dataset.key),
    rots: r.querySelectorAll('.pa-rot svg').length, rotOn: (r.querySelector('.pa-rot.on') || {dataset: {}}).dataset.rot,
    screens: Array.from(r.querySelectorAll('.pa-scr')).map((x) => x.dataset.kind + (x.classList.contains('on') ? '+' : '-')),
    shots, hours: r.querySelectorAll('.pa-hr').length, nightN: r.querySelectorAll('.pa-hr.n').length,
    numbers: r.querySelectorAll('input[type=number]').length, text: r.querySelectorAll('input[type=text]').length,
    saved: (r.querySelector('.pa-saved') || {}).textContent || '',
    mode: (r.querySelector('.pa-mode') || {}).textContent || '',
    wide: document.documentElement.scrollWidth > window.innerWidth + 1,
    nightHtml: ((r.querySelector('.pa-night') || {}).outerHTML || 'none').slice(380, 1400), cards: Array.from(r.querySelectorAll('.pa-card h2')).map((x) => x.textContent),
  };
};

(async () => {
  const b = await chromium.launch();
  for (const vw of [[1440, 1000, 'desktop'], [390, 860, 'phone']]) {
    const ctx = await b.newContext({viewport: {width: vw[0], height: vw[1]}, deviceScaleFactor: 2, ignoreHTTPSErrors: true, colorScheme: 'dark'});
    const p = await ctx.newPage();
    const errors = [], previews = [], saves = [];
    p.on('pageerror', (e) => errors.push(String(e).slice(0, 300)));
    let modReads = 0;
    p.on('request', (r) => {
      if (r.method() === 'GET' && /\/api\/modules$/.test(r.url())) modReads++;
      if (r.method() !== 'POST') return;
      if (/\/api\/m\/pirateaudio\/x\/preview$/.test(r.url())) previews.push(JSON.parse(r.postData() || '{}'));
      if (/\/api\/m\/pirateaudio\/settings$/.test(r.url())) saves.push(JSON.parse(r.postData() || '{}'));
    });
    p.setDefaultTimeout(20000);
    const W = vw[2] + ': ';
    try {
      await p.goto(cfg.base + '/', {waitUntil: 'domcontentloaded'});
      await p.waitForSelector('input[type=password]');
      await p.fill('input[type=password]', cfg.password);
      await p.keyboard.press('Enter');
      await p.waitForFunction(() => !document.querySelector('input[type=password]'), null, {timeout: 20000});
      await p.evaluate(() => { location.hash = '#/m/pirateaudio'; });
      try { await p.waitForSelector('.pa-set .pa-scr', {timeout: 20000}); } catch (e) {
        await p.screenshot({path: cfg.shots + '/pirate-' + vw[2] + '-nopage.png'});
        throw new Error('no page: ' + (await p.evaluate(() => document.body.innerText.slice(0, 300))) + ' errors ' + JSON.stringify(errors));
      }
      await wait(1800);   // the status poll fills the badge
      // (1.15.3) a reboot due while the HAT runs: a calm note, not "switch the HAT on"
      const bn = await p.evaluate(() => [...document.querySelectorAll('.banner')].map((b) => b.className + ' ' + b.innerText).join(' | '));
      ok(/The HAT runs/.test(bn) && !/switch the HAT on/.test(bn) && /banner info/.test(bn), W + 'the reboot note for a running HAT: ' + bn.slice(0, 300));
      if (vw[2] === 'desktop') {   // (1.15.3) the menu's dots re-read: not only once at load
        const r0 = modReads;
        for (let i = 0; i < 40 && modReads === r0; i++) await wait(500);
        ok(modReads > r0, W + 'the menu re-reads the modules for its dots: ' + r0 + ' -> ' + modReads);
      }
      let s = await p.evaluate(look);
      ok(s && ['brightness', 'dim_level', 'night_level'].every((k) => s.sliders.includes(k)), W + 'the brightness sliders: ' + JSON.stringify(s && s.sliders));
      ok(s && s.numbers === 0 && s.text === 0, W + 'no number or text boxes left: ' + JSON.stringify(s && [s.numbers, s.text]));
      ok(s && s.rots === 4 && s.rotOn === (vw[2] === 'desktop' ? '270' : '90'), W + 'four orientations, 270 chosen: ' + JSON.stringify(s && [s.rots, s.rotOn]));
      ok(s && s.screens.length === 8 && (vw[2] !== 'desktop' || s.screens.every((x) => x.endsWith('+'))), W + 'eight screens, all shown: ' + JSON.stringify(s && s.screens));
      ok(s && s.shots.length === 8 && s.shots.every((n) => n > 6), W + 'every thumbnail drawn: ' + JSON.stringify(s && s.shots));
      ok(s && s.hours === 24 && s.nightN === (vw[2] === 'desktop' ? 9 : 10), W + '24 hours, 9 of them night (22-07): ' + JSON.stringify(s && [s.hours, s.nightN]));
      ok(s && /PWM/.test(s.mode), W + 'how the brightness is made: ' + JSON.stringify(s && s.mode));
      ok(s && !s.wide, W + 'nothing wider than the window');
      await p.screenshot({path: cfg.shots + '/pirate-' + vw[2] + '.png', fullPage: true});
      if (vw[2] === 'desktop') {
        // the brightness slider dragged by the mouse: previews while it moves, one save when let go
        const box = await p.locator('input.pa-range[data-key="brightness"]').boundingBox();
        await p.mouse.move(box.x + box.width * 0.58, box.y + box.height / 2);
        await p.mouse.down();
        for (let i = 1; i <= 10; i++) { await p.mouse.move(box.x + box.width * (0.58 - i * 0.04), box.y + box.height / 2); await wait(30); }
        await p.mouse.up();
        await wait(900);
        ok(previews.length >= 2 && previews.every((x) => typeof x.brightness === 'number'), W + 'previews while dragging: ' + JSON.stringify(previews));
        ok(previews.length <= 9, W + 'previews throttled: ' + previews.length);
        const sb = saves.filter((x) => 'brightness' in x);
        ok(sb.length === 1 && sb[0].brightness < 60, W + 'one save of the brightness, on release: ' + JSON.stringify(saves));
        s = await p.evaluate(look);
        ok(s && /Saved/.test(s.saved), W + 'it says saved: ' + JSON.stringify(s && s.saved));
        // the dimmed level previews a level
        previews.length = 0;
        await p.evaluate(() => { const r = document.querySelector('input.pa-range[data-key="dim_level"]'); r.value = 20; r.dispatchEvent(new Event('input')); });
        await wait(200);
        ok(previews.some((x) => x.level === 20), W + 'the dimmed level previewed: ' + JSON.stringify(previews));
        // an orientation clicked: tried and saved
        previews.length = 0; saves.length = 0;
        await p.click('.pa-rot[data-rot="90"]');
        await wait(800);
        ok(previews.some((x) => x.rotation === 90) && saves.some((x) => x.rotation === '90'), W + 'the orientation previewed and saved: ' + JSON.stringify([previews, saves]));
        s = await p.evaluate(look);
        ok(s && s.rotOn === '90', W + '90 chosen now');
        // the screens: Now moved before Home by its arrow, Clock hidden by its switch
        saves.length = 0;
        await p.click('.pa-scr[data-kind="now"] .pa-mv[title="Earlier"]');
        await wait(150);
        await p.click('.pa-scr[data-kind="clock"] .pa-tg');
        await wait(800);
        s = await p.evaluate(look);
        ok(s && s.screens[0] === 'now+' && s.screens[1] === 'home+' && s.screens.includes('clock-') && s.screens[s.screens.length - 1] === 'clock-',
          W + 'reordered and one hidden (hidden ones last): ' + JSON.stringify(s && s.screens));
        const ls = saves.filter((x) => x.screens).pop();
        ok(ls && ls.screens.startsWith('now,home') && !ls.screens.includes('clock'), W + 'the screens saved: ' + JSON.stringify(saves));
        // dragged: Gateway dropped on Deck
        saves.length = 0;
        await p.dragAndDrop('.pa-scr[data-kind="gateway"]', '.pa-scr[data-kind="deck"]');
        await wait(800);
        s = await p.evaluate(look);
        const gi = s.screens.indexOf('gateway+'), di = s.screens.indexOf('deck+');
        ok(gi >= 0 && di >= 0 && gi < di, W + 'dragged before Deck: ' + JSON.stringify(s.screens));
        // the night's start moved to 21:00
        saves.length = 0;
        await p.evaluate(() => { const r = document.querySelector('input.pa-hr-r[data-key="night_from"]'); r.value = 21; r.dispatchEvent(new Event('input')); r.dispatchEvent(new Event('change')); });
        await wait(800);
        s = await p.evaluate(look);
        ok(s && s.nightN === 10 && saves.some((x) => x.night_from === 21), W + 'the night from 21:00, saved: ' + JSON.stringify([s && s.nightN, saves]));
        await p.screenshot({path: cfg.shots + '/pirate-desktop-after.png', fullPage: true});
        await p.locator('.pa-screens').screenshot({path: cfg.shots + '/pirate-screens.png'});
      }
      ok(!errors.length, W + 'no page errors: ' + JSON.stringify(errors));
    } catch (e) {
      out.bad.push(W + String(e).slice(0, 400));
    }
    await ctx.close();
  }
  await b.close();
  console.log(JSON.stringify(out));
})();
