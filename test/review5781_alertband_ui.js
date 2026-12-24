// The page half of test/review5781_alertband_ui.py: Settings > Alerts > The band at the top.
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
  for (const vw of [[1440, 1200, 'desktop'], [390, 2000, 'phone']]) {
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
    await p.waitForFunction(() => window.STATE && STATE.status && STATE.status.alert_band, null, {timeout: 15000});
    await p.evaluate(() => { showTab('control'); showControlSection('msg-alerts'); });
    await wait(1200);
    const look = () => p.evaluate(() => {
      const box = document.getElementById('alertband-kinds');
      const groups = Array.from(box.querySelectorAll('.abk-g')).map((g) => ({
        head: g.querySelector('.abk-h').textContent,
        rows: Array.from(g.querySelectorAll('.abk-r')).map((r) => ({t: r.querySelector('.t').textContent,
          on: r.querySelector('input').checked, tags: r.querySelector('.tags').textContent}))}));
      return {groups, band: document.getElementById('alertband').classList.contains('show'),
              bandText: document.getElementById('alertband-texts') ? document.getElementById('alertband-texts').textContent : ''};
    });
    let L = await look();
    // (5.87) and Bluetooth security, the Bluetooth sniffers'
    ok(L.groups.length === 4 && /^Bluetooth security/.test(L.groups[3].head), W + 'four groups: ' + L.groups.map((g) => g.head).join(' | '));
    const row = (t) => [].concat(...L.groups.map((g) => g.rows)).find((r) => r.t === t) || {};
    ok(row('Interference on the Zigbee channel').on === false && row('2.4 GHz jamming').on === true, W + 'the defaults');
    // on the phone (after the desktop switched jamming off and back): its alert was taken off, the message stands
    const jam = vw[2] === 'desktop';
    ok((jam ? /1 standing/.test(row('2.4 GHz jamming').tags) : !/standing/.test(row('2.4 GHz jamming').tags))
       && /1 standing/.test(row('Messages sent as alerts').tags), W + 'what stands, per kind');
    ok(L.band && (jam ? /jamming/ : /cellar/).test(L.bandText), W + 'the band: ' + L.bandText);
    const card = await p.$('#alertband-card');
    await card.scrollIntoViewIfNeeded();
    await p.screenshot({path: path.join(cfg.shots, 'band-' + vw[2] + '.png'), fullPage: false});
    if (vw[2] === 'desktop') {
      // jamming off: off the band at once
      await p.evaluate(() => {
        const r = Array.from(document.querySelectorAll('#alertband-kinds .abk-r')).find((x) => x.querySelector('.t').textContent === '2.4 GHz jamming');
        r.querySelector('label.sw').click();
      });
      await wait(1500);
      L = await look();
      ok(row('2.4 GHz jamming').on === false && /changed/.test(row('2.4 GHz jamming').tags), W + 'switched off, marked changed');
      ok(!/jamming/.test(L.bandText), W + 'off the band at once: ' + L.bandText);
      await p.evaluate(() => document.getElementById('alertband-defaults').click());
      await wait(1500);
      L = await look();
      ok(row('2.4 GHz jamming').on === true && !/changed/.test(row('2.4 GHz jamming').tags), W + 'back to the defaults');
    }
    // (5.78.1 / 1.6.1) pasting: a JSON line's quotes and comma go, a limited box is not cut, a one-digit box is left alone
    const pasted = await p.evaluate(() => {
      const paste = (box, text) => {
        const dt = new DataTransfer(); dt.setData('text/plain', text);
        box.focus(); box.setSelectionRange(box.value.length, box.value.length);
        const ev = new ClipboardEvent('paste', {clipboardData: dt, bubbles: true, cancelable: true});
        box.dispatchEvent(ev);
        return ev.defaultPrevented;
      };
      const mk = (max, type) => { const i = document.createElement('input'); i.type = type || 'password'; if (max) i.maxLength = max;
        document.body.appendChild(i); return i; };
      const a = mk(16), b = mk(0, 'text'), c = mk(1, 'text'), d2 = mk(16);
      paste(a, '"Ab1xY9=fakeKEy7",');
      paste(b, '  spaced value  ');
      const cTook = paste(c, '"123456"');
      paste(d2, 'Ab1xY9=fakeKEy7!!');
      const out = {a: a.value, b: b.value, c: cTook, d: d2.value};
      [a, b, c, d2].forEach((x) => x.remove());
      return out;
    });
    ok(pasted.a === 'Ab1xY9=fakeKEy7' && pasted.b === 'spaced value' && pasted.c === false && pasted.d === 'Ab1xY9=fakeKEy7!!',
       W + 'pasting: ' + JSON.stringify(pasted));
    const wide = await p.evaluate(() => document.documentElement.scrollWidth - window.innerWidth);
    ok(wide <= 1, W + 'nothing wider than the window: ' + wide);
    ok(errors.length === 0, W + 'no page errors: ' + errors.join(' | '));
    await Promise.race([ctx.close(), wait(8000)]);
  }
  console.log(JSON.stringify(out));
  await Promise.race([b.close(), wait(8000)]);
  process.exit(0);
})().catch((e) => { out.bad.push('crashed: ' + String(e).slice(0, 300)); console.log(JSON.stringify(out)); process.exit(0); });
