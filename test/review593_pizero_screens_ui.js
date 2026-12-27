// The page half of test/review593_pizero_screens.py: the gateway sheet's Display section (esp32 PROTOCOL.md 26) for a
// Raspberry Pi - the screens kept, each with its widgets and a live 240 x 240 preview drawn as the display draws it;
// a widget added and sent; on a desktop and a phone. Screenshots into cfg.shots. Prints {bad, said, checked}.
const { chromium } = require('playwright');
const fs = require('fs');
const cfg = JSON.parse(process.env.H_CFG);
const out = {bad: [], said: [], checked: 0};
const ok = (cond, what) => { out.checked++; if (!cond) out.bad.push(what); return cond; };
const wait = (ms) => new Promise((r) => setTimeout(r, ms));
fs.mkdirSync(cfg.shots, {recursive: true});

const look = () => {
  const s = document.querySelector('#esp-sheet .esp-sh-sec[data-sec="pscreens"]');
  if (!s || s.hidden) return null;
  const cvs = Array.from(s.querySelectorAll('.esp-ps-prev canvas'));
  // how much of each preview is drawn (not the background): a preview that draws nothing shows ~0
  const drawn = cvs.map((c) => {
    const d = c.getContext('2d').getImageData(0, 0, c.width, c.height).data;
    let n = 0;
    for (let i = 0; i < d.length; i += 16) if (Math.abs(d[i] - 13) + Math.abs(d[i + 1] - 17) + Math.abs(d[i + 2] - 23) > 30) n++;
    return n;
  });
  return {
    screens: s.querySelectorAll('.esp-ps-scr').length, widgets: s.querySelectorAll('.esp-ps-w').length, drawn,
    facts: Array.from(s.querySelectorAll('.esp-fact')).map((f) => f.querySelector('.k').textContent + '=' + f.querySelector('.v').textContent),
    saveOn: !(s.querySelector('.esp-ps-save') || {disabled: true}).disabled,
    wide: document.documentElement.scrollWidth > window.innerWidth + 1,
    nav: Array.from(document.querySelectorAll('#esp-sheet .esp-sh-nav button')).map((b) => b.textContent)};
};

(async () => {
  const b = await chromium.launch();
  for (const vw of [[1440, 1000, 'desktop'], [390, 844, 'phone']]) {
    const ctx = await b.newContext({viewport: {width: vw[0], height: vw[1]}, deviceScaleFactor: 2});
    const p = await ctx.newPage();
    const errors = [];
    p.on('pageerror', (e) => errors.push(String(e).slice(0, 300)));
    p.setDefaultTimeout(30000);
    const W = vw[2] + ': ';
    try {
      await p.goto(cfg.base + '/');
      await p.evaluate(async (pw) => fetch('?api=login', {method: 'POST', credentials: 'same-origin',
        headers: {'Content-Type': 'application/json'}, body: JSON.stringify({name: 'owner', password: pw})}), cfg.password);
      await p.goto(cfg.base + '/?r=1');
      await p.waitForFunction(() => window.STATE && STATE.status, null, {timeout: 20000});
      await p.evaluate(() => { showTab('control'); showControlSection('dev-devices'); });
      await p.waitForFunction(() => document.querySelectorAll('#esp-host .esp-gwt').length >= 2, null, {timeout: 20000});
      await p.evaluate((g) => { espGwOpen(g, 'pscreens'); }, cfg.gw);
      await p.waitForFunction(() => document.querySelector('#esp-sheet .esp-ps-scr'), null, {timeout: 20000});
      await wait(600);
      let s = await p.evaluate(look);
      ok(s && s.nav.some((t) => /Display/.test(t)), W + 'the nav has Display: ' + JSON.stringify(s && s.nav));
      ok(s && s.screens === 2 && s.widgets === (vw[2] === 'desktop' ? 6 : 7), W + 'two screens and their widgets: ' + JSON.stringify(s && [s.screens, s.widgets]));
      ok(s && s.drawn.length === 2 && s.drawn.every((n) => n > 400), W + 'both previews drawn: ' + JSON.stringify(s && s.drawn));
      ok(s && s.facts.some((f) => /^On the gateway=rev \d+, in sync$/.test(f)), W + 'in sync: ' + JSON.stringify(s && s.facts));
      ok(s && !s.wide, W + 'nothing wider than the window');
      await p.evaluate(() => document.querySelector('#esp-sheet .esp-ps-scr').scrollIntoView({block: 'start'}));
      await wait(300);
      await p.screenshot({path: cfg.shots + '/zigmon-' + vw[2] + '-pscreens.png'});
      if (vw[2] === 'desktop') {
        // a widget added to the second screen: a gauge of the LED is no number, so a big value; then sent
        const before = s.drawn[1];
        await p.evaluate(() => {
          const scr = document.querySelectorAll('#esp-sheet .esp-ps-scr')[1];
          const add = Array.from(scr.querySelectorAll('button')).filter((x) => /Add a widget/.test(x.textContent))[0];
          add.click();
        });
        await wait(300);
        await p.evaluate(() => {
          const scr = document.querySelectorAll('#esp-sheet .esp-ps-scr')[1];
          const w = scr.querySelectorAll('.esp-ps-w');
          const sel = w[w.length - 1].querySelector('select');
          sel.value = 'text'; sel.dispatchEvent(new Event('change'));
        });
        await wait(300);
        await p.evaluate(() => {
          const scr = document.querySelectorAll('#esp-sheet .esp-ps-scr')[1];
          const w = scr.querySelectorAll('.esp-ps-w');
          const inputs = w[w.length - 1].querySelectorAll('input[type=text]');
          const t = inputs[inputs.length - 1];
          t.value = 'Feed the cat'; t.dispatchEvent(new Event('input'));
        });
        await wait(200);
        s = await p.evaluate(look);
        ok(s && s.widgets === 7 && s.saveOn, W + 'a widget added, Save on: ' + JSON.stringify(s && [s.widgets, s.saveOn]));
        ok(s && s.drawn[1] !== before, W + 'the preview follows the edit: ' + JSON.stringify(s && [before, s.drawn[1]]));
        await p.evaluate(() => document.querySelector('#esp-sheet .esp-ps-save').click());
        await p.waitForFunction(() => { const f = Array.from(document.querySelectorAll('#esp-sheet .esp-sh-sec[data-sec="pscreens"] .esp-fact .v')).map((x) => x.textContent); return f.some((t) => /rev 2/.test(t)); }, null, {timeout: 15000});
        ok(true, W + 'sent as rev 2');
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
