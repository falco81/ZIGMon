// The page half of test/review5781_sensorkinds.py: Settings > Devices > The Sensors page, and the Sensors page itself.
const { chromium } = require('playwright');
const fs = require('fs');
const path = require('path');
const cfg = JSON.parse(process.env.H_CFG);
const out = {bad: [], checked: 0};
const ok = (c, w) => { out.checked++; if (!c) out.bad.push(w); return c; };
const wait = (ms) => new Promise((r) => setTimeout(r, ms));
fs.mkdirSync(cfg.shots, {recursive: true});
setTimeout(() => { out.bad.push('over 200 s'); console.log(JSON.stringify(out)); process.exit(0); }, 200000);
(async () => {
  const b = await chromium.launch();
  for (const vw of [[1440, 1300, 'desktop'], [390, 2200, 'phone']]) {
    const W = vw[2] + ': ';
    const ctx = await b.newContext({viewport: {width: vw[0], height: vw[1]}, colorScheme: 'dark'});
    const p = await ctx.newPage();
    const errors = [];
    p.on('pageerror', (e) => errors.push(String(e).slice(0, 200)));
    p.setDefaultTimeout(15000);
    await p.goto(cfg.base + '/');
    await p.evaluate(async () => fetch('?api=login', {method: 'POST', credentials: 'same-origin',
      headers: {'Content-Type': 'application/json'}, body: JSON.stringify({name: 'owner', password: 'owner pass 12'})}));
    await p.goto(cfg.base + '/');
    await p.waitForFunction(() => window.STATE && STATE.status && STATE.status.sensors_hidden && (STATE.status.esp || {}).entities, null, {timeout: 15000});
    const sensorsShown = async () => { await p.evaluate(() => showTab('sensors')); await wait(700);
      return p.evaluate(() => ({n: document.querySelectorAll('#sensor-cards .dev').length,
        text: document.getElementById('sensor-cards').textContent,
        note: (document.getElementById('sensors-hidden-note') || {}).textContent || '',
        noteHidden: !document.getElementById('sensors-hidden-note') || document.getElementById('sensors-hidden-note').hidden})); };
    let S = await sensorsShown();
    ok(/Zigbee channel 15 noise/.test(S.text) && /Zigbee devices heard/.test(S.text) && S.noteHidden, W + 'every card at first: ' + S.n);
    await p.evaluate(() => { showTab('control'); showControlSection('dev-devices'); });
    await wait(900);
    const look = () => p.evaluate(() => Array.from(document.querySelectorAll('#sensorkinds .abk-g')).map((g) => ({
      head: g.querySelector('.abk-h').textContent,
      rows: Array.from(g.querySelectorAll('.abk-r')).map((r) => ({t: r.querySelector('.t').textContent, n: r.querySelector('.tag').textContent,
        on: r.querySelector('input').checked}))})));
    let L = await look();
    const rows = () => [].concat(...L.map((g) => g.rows));
    const row = (t) => rows().find((r) => r.t === t) || {};
    ok(L.some((g) => /EFR32 radio/.test(g.head)) && L.some((g) => /Zigbee monitor/.test(g.head)), W + 'grouped by module: ' + L.map((g) => g.head).join(' | '));
    ok(row('Zigbee channel N noise').n === '16 cards', W + 'the sixteen channels are one kind: ' + JSON.stringify(row('Zigbee channel N noise')));
    ok(row('Zigbee devices heard').on === true, W + 'shown at first');
    await (await p.$('#sensorkinds-card')).scrollIntoViewIfNeeded();
    await p.screenshot({path: path.join(cfg.shots, 'kinds-' + vw[2] + '.png')});
    if (vw[2] === 'desktop') {
      const flip = (t) => p.evaluate((t) => {
        const r = Array.from(document.querySelectorAll('#sensorkinds .abk-r')).find((x) => x.querySelector('.t').textContent === t);
        r.querySelector('label.sw').click();
      }, t);
      await flip('Zigbee devices heard');
      await wait(1200);
      await flip('Zigbee channel N noise');
      await wait(1200);
      L = await look();
      ok(row('Zigbee devices heard').on === false && row('Zigbee channel N noise').on === false, W + 'switched off');
      S = await sensorsShown();
      ok(!/Zigbee devices heard/.test(S.text) && !/channel 15 noise/.test(S.text) && /Zigbee traffic/.test(S.text), W + 'off the Sensors page: ' + S.n);
      ok(!S.noteHidden && /17 cards/.test(S.note), W + 'the note says so: ' + S.note);
      await p.screenshot({path: path.join(cfg.shots, 'sensors-' + vw[2] + '.png')});
      // find, then the group switch, then show every kind
      await p.evaluate(() => { showTab('control'); showControlSection('dev-devices'); });
      await wait(700);
      await p.fill('#sensorkinds-find', 'traffic');
      await wait(300);
      L = await look();
      ok(rows().length === 1 && rows()[0].t === 'Zigbee traffic', W + 'find narrows: ' + rows().map((r) => r.t));
      await p.fill('#sensorkinds-find', '');
      await wait(300);
      await p.evaluate(() => document.getElementById('sensorkinds-all').click());
      await wait(1500);
      L = await look();
      ok(rows().every((r) => r.on), W + 'show every kind');
    }
    const wide = await p.evaluate(() => document.documentElement.scrollWidth - window.innerWidth);
    ok(wide <= 1, W + 'nothing wider than the window: ' + wide);
    ok(errors.length === 0, W + 'no page errors: ' + errors.join(' | '));
    await Promise.race([ctx.close(), wait(8000)]);
  }
  console.log(JSON.stringify(out));
  await Promise.race([b.close(), wait(8000)]);
  process.exit(0);
})().catch((e) => { out.bad.push('crashed: ' + String(e).slice(0, 300)); console.log(JSON.stringify(out)); process.exit(0); });
