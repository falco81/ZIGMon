// The page half of test/review595_core2_screens.py: the gateway sheet's Display section (esp32 PROTOCOL.md 26.3 / 26.4)
// for an M5Stack Core2. Its screens are drawn 320 x 240 as the Core2 draws them (thumbnails, the stage, the templates),
// the grid's boxes sit where the Core2 lays them out (x 4 + 52 per column, y 28 + 33 per row), X / Y in its top row, a
// widget's panel says a tap runs its item; a box moved by one Core2 cell lands one cell over and is sent. A Core2 whose
// firmware does not draw them says so; the Pi's section stays 240 x 240. On a desktop and a phone. Screenshots into
// cfg.shots. Prints {bad, checked}.
const { chromium } = require('playwright');
const fs = require('fs');
const cfg = JSON.parse(process.env.H_CFG);
const out = {bad: [], checked: 0};
const ok = (cond, what) => { out.checked++; if (!cond) out.bad.push(what); return cond; };
const wait = (ms) => new Promise((r) => setTimeout(r, ms));
fs.mkdirSync(cfg.shots, {recursive: true});

const look = () => {
  const s = document.querySelector('#esp-sheet .esp-sh-sec[data-sec="pscreens"]');
  if (!s || s.hidden) return null;
  const ink = (c) => {
    if (!c) return -1;
    const d = c.getContext('2d').getImageData(0, 0, c.width, c.height).data;
    let n = 0;
    for (let i = 0; i < d.length; i += 4 * 7) if (Math.abs(d[i] - 13) + Math.abs(d[i + 1] - 17) + Math.abs(d[i + 2] - 23) > 30) n++;
    return n;
  };
  const stage = s.querySelector('.esp-ps-stage canvas'), sb = s.querySelector('.esp-ps-stage') && s.querySelector('.esp-ps-stage').getBoundingClientRect();
  const box = (id) => { const b = s.querySelector('.esp-ps-box[data-id="' + id + '"]'); return b ? [b.style.left, b.style.top, b.style.width, b.style.height].map(parseFloat) : null; };
  const chip = s.querySelector('.esp-ps-xy.x');
  return {
    thumbs: Array.from(s.querySelectorAll('.esp-ps-thumb:not(.esp-ps-add) canvas')).map((c) => [c.width, c.height, ink(c)]),
    stage: stage ? [stage.width, stage.height, ink(stage)] : null, ratio: sb ? sb.width / sb.height : 0,
    led: box('led'), lamp: box('lamp'), chipTop: chip ? parseFloat(chip.style.top) : null, chipLeft: chip ? parseFloat(chip.style.left) : null,
    facts: Array.from(s.querySelectorAll('.esp-fact')).map((f) => f.querySelector('.k').textContent + '=' + f.querySelector('.v').textContent),
    tap: (s.querySelector('.esp-ps-tap') || {}).textContent || '', nofw: !!s.querySelector('.esp-ps-nofw'),
    wideCls: s.querySelector('.esp-ps').classList.contains('wide'),
    wide: document.documentElement.scrollWidth > window.innerWidth + 1,
    nav: Array.from(document.querySelectorAll('#esp-sheet .esp-sh-nav button')).map((b) => b.textContent),
    screens: JSON.parse(JSON.stringify(ESP_PS.screens || []))};
};
const near = (a, b) => Math.abs(a - b) < 0.05;

(async () => {
  const b = await chromium.launch();
  for (const vw of [[1440, 1000, 'desktop'], [390, 844, 'phone']]) {
    const ctx = await b.newContext({viewport: {width: vw[0], height: vw[1]}, deviceScaleFactor: 2});
    const p = await ctx.newPage();
    const errors = [];
    p.on('pageerror', (e) => errors.push(String(e).slice(0, 300)));
    p.setDefaultTimeout(30000);
    const W = vw[2] + ': ';
    const open = async (gw) => {
      await p.evaluate(() => { ESP_PS.gw = null; ESP_PS.d = null; });
      await p.evaluate((g) => { espGwOpen(g, 'pscreens'); }, gw);
      await p.waitForFunction(() => document.querySelector('#esp-sheet .esp-ps-stage') && ESP_PS.d, null, {timeout: 20000});
      await wait(600);
      return p.evaluate(look);
    };
    try {
      await p.goto(cfg.base + '/');
      await p.evaluate(async (pw) => fetch('?api=login', {method: 'POST', credentials: 'same-origin',
        headers: {'Content-Type': 'application/json'}, body: JSON.stringify({name: 'owner', password: pw})}), cfg.password);
      await p.goto(cfg.base + '/?r=1');
      await p.waitForFunction(() => window.STATE && STATE.status, null, {timeout: 20000});
      await p.evaluate(() => { showTab('control'); showControlSection('dev-devices'); });
      await p.waitForFunction(() => document.querySelectorAll('#esp-host .esp-gwt').length >= 4, null, {timeout: 20000});

      // the Core2
      let s = await open(cfg.c2);
      ok(s && s.nav.some((t) => /Display/.test(t)), W + 'the Core2\'s sheet has Display: ' + JSON.stringify(s && s.nav));
      ok(s && s.wideCls && s.facts.some((f) => f === 'Display=320 \u00d7 240, touch'), W + 'its display said: ' + JSON.stringify(s && s.facts));
      ok(s && s.thumbs.length === 2 && s.thumbs.every((t) => t[0] === 320 && t[1] === 240 && t[2] > 150), W + 'the screens as 320 x 240 thumbnails: ' + JSON.stringify(s && s.thumbs));
      ok(s && s.stage && s.stage[0] === 1280 && s.stage[1] === 960 && s.stage[2] > 2000, W + 'the stage drawn 320 x 240 (x4): ' + JSON.stringify(s && s.stage));
      ok(s && s.ratio > 1.25 && s.ratio < 1.42, W + 'the stage is 4:3: ' + (s && s.ratio));
      // led at [x, y, w, h] (first [0, 0, 3, 3]; the phone after the desktop's move [0, 3, 3, 2]): (4 + 52 x, 28 + 33 y),
      // 52 w x 33 h of 320 x 240; lamp at [3, 0, 3, 3]: x 160
      const la = s && (s.screens[0].widgets || []).filter((w) => w.id === 'led')[0].at;
      ok(s && s.led && la && near(s.led[0], (4 + 52 * la[0]) / 320 * 100) && near(s.led[1], (28 + 33 * la[1]) / 240 * 100) &&
        near(s.led[2], 52 * la[2] / 320 * 100) && near(s.led[3], 33 * la[3] / 240 * 100),
        W + 'a box where the Core2 draws the widget: ' + JSON.stringify(s && [s.led, la]));
      ok(s && s.lamp && near(s.lamp[0], 160 / 320 * 100), W + 'the next column at x 160: ' + JSON.stringify(s && s.lamp));
      ok(s && near(s.chipTop, 3 / 240 * 100) && near(s.chipLeft, 30 / 320 * 100), W + 'X in the top row: ' + JSON.stringify(s && [s.chipTop, s.chipLeft]));
      ok(s && !s.wide, W + 'nothing wider than the window');
      await p.evaluate(() => document.querySelector('#esp-sheet .esp-ps-strip').scrollIntoView({block: 'start'}));
      await wait(250);
      await p.screenshot({path: cfg.shots + '/zigmon-' + vw[2] + '-core2-pscreens.png'});
      // the value widget chosen: its panel says a tap runs it
      await p.evaluate(() => { const box = document.querySelector('#esp-sheet .esp-ps-box[data-id="led"]');
        box.dispatchEvent(new PointerEvent('pointerdown', {bubbles: true, button: 0, clientX: 1, clientY: 1}));
        window.dispatchEvent(new PointerEvent('pointerup', {bubbles: true})); });
      await wait(300);
      s = await p.evaluate(look);
      ok(s && /A tap on the display runs/.test(s.tap), W + 'the widget\'s panel says a tap runs it: ' + JSON.stringify(s && s.tap));
      if (vw[2] === 'desktop') {
        // moved one Core2 cell right by its box: lands at column 1, and is sent
        const bx = await (await p.$('#esp-sheet .esp-ps-box[data-id="led"]')).boundingBox();
        const ovb = await (await p.$('#esp-sheet .esp-ps-ov')).boundingBox(), cw = ovb.width * 52 / 320;
        await p.mouse.move(bx.x + bx.width / 2, bx.y + bx.height / 2);
        await p.mouse.down();
        const ch = ovb.height * 33 / 240;
        await p.mouse.move(bx.x + bx.width / 2 + cw * 1.05, bx.y + bx.height / 2 + ch * 1.05, {steps: 8});
        await p.mouse.up();
        await wait(400);
        s = await p.evaluate(look);
        const led = s && (s.screens[0].widgets || []).filter((w) => w.id === 'led')[0];
        ok(led && led.at[0] === 1 && led.at[1] === 1, W + 'moved one Core2 cell right and down: ' + JSON.stringify(led));
        // (the lamp was at [3, 0]: the led box now overlaps it - put it back to the left column below)
        await p.evaluate(() => { const w = ESP_PS.screens[0].widgets.filter((x) => x.id === 'led')[0]; w.at = [0, 3, 3, 2];
          ESP_PS.screens[0].widgets = ESP_PS.screens[0].widgets.filter((x) => x.id !== 'gws' && x.id !== 'note'); });
        await p.evaluate(() => document.querySelector('#esp-sheet .esp-ps-thumb.on').click());
        await wait(300);
        await p.evaluate(() => document.querySelector('#esp-sheet .esp-ps-save').click());
        await p.waitForFunction(() => !ESP_PS.dirty, null, {timeout: 15000});
        ok(true, W + 'saved');
        // a new screen from a template: its picture 4:3
        await p.evaluate(() => document.querySelector('#esp-sheet .esp-ps-add').click());
        await p.waitForFunction(() => document.querySelectorAll('.esp-ps-tpl').length >= 2, null, {timeout: 5000});
        await wait(300);
        const tp = await p.evaluate(() => { const c = document.querySelector('.esp-ps-tpl canvas'), r = c.getBoundingClientRect(); return [c.width, c.height, r.width / r.height]; });
        ok(tp[0] === 320 && tp[1] === 240 && tp[2] > 1.25 && tp[2] < 1.42, W + 'the templates drawn 320 x 240: ' + JSON.stringify(tp));
        await p.screenshot({path: cfg.shots + '/zigmon-desktop-core2-templates.png'});
        await p.evaluate(() => closeZModal());
        await wait(200);
      }
      // an older Core2: said why nothing is sent
      s = await open(cfg.old);
      ok(s && s.nofw, W + 'the older Core2 says its firmware does not draw them');
      // the Pi: still 240 x 240, its grid, no tap note
      s = await open(cfg.pi);
      ok(s && !s.wideCls && s.facts.some((f) => f === 'Display=240 \u00d7 240, buttons'), W + 'the Pi\'s display said: ' + JSON.stringify(s && s.facts));
      ok(s && s.stage && s.stage[0] === 960 && s.stage[1] === 960 && s.ratio > 0.95 && s.ratio < 1.05, W + 'the Pi\'s stage 240 x 240: ' + JSON.stringify(s && [s.stage, s.ratio]));
      ok(s && s.led && near(s.led[0], 6 / 240 * 100) && near(s.led[1], 30 / 240 * 100) && near(s.led[2], 114 / 240 * 100), W + 'the Pi\'s grid: ' + JSON.stringify(s && s.led));
      ok(s && s.thumbs.every((t) => t[0] === 240 && t[1] === 240), W + 'the Pi\'s thumbnails 240 x 240');
      if (vw[2] === 'desktop') await p.screenshot({path: cfg.shots + '/zigmon-desktop-pi-pscreens.png'});
      ok(!errors.length, W + 'no page errors: ' + JSON.stringify(errors));
    } catch (e) {
      try { await p.screenshot({path: cfg.shots + '/zigmon-' + vw[2] + '-fail.png'}); } catch (e3) { /* the page went */ }
      out.bad.push(W + String(e).slice(0, 400) + (errors.length ? ' - page errors: ' + JSON.stringify(errors) : ''));
    }
    await ctx.close();
  }
  await b.close();
  console.log(JSON.stringify(out));
})();
