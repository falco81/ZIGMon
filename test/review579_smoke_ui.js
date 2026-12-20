// The page half of test/review579_smoke_ui.py: the smoke detectors' section and cards on the Sensors page.
const { chromium } = require('playwright');
const fs = require('fs');
const path = require('path');
const cfg = JSON.parse(process.env.H_CFG);
const out = {bad: [], checked: 0};
const ok = (c, w) => { out.checked++; if (!c) out.bad.push(w); return c; };
const wait = (ms) => new Promise((r) => setTimeout(r, ms));
fs.mkdirSync(cfg.shots, {recursive: true});
setTimeout(() => { out.bad.push('over 250 s'); console.log(JSON.stringify(out)); process.exit(0); }, 250000);
(async () => {
  const b = await chromium.launch();
  for (const vw of [[1440, 1300, 'desktop'], [390, 2400, 'phone']]) {
    const W = cfg.phase + ' ' + vw[2] + ': ';
    const ctx = await b.newContext({viewport: {width: vw[0], height: vw[1]}, colorScheme: 'dark'});
    const p = await ctx.newPage();
    const errors = [];
    p.on('pageerror', (e) => errors.push(String(e).slice(0, 200)));
    p.setDefaultTimeout(15000);
    await p.goto(cfg.base + '/');
    await p.evaluate(async () => fetch('?api=login', {method: 'POST', credentials: 'same-origin',
      headers: {'Content-Type': 'application/json'}, body: JSON.stringify({name: 'owner', password: 'owner pass 12'})}));
    await p.goto(cfg.base + '/');
    await p.waitForFunction(() => window.STATE && STATE.status && (STATE.status.devices || []).length >= 4, null, {timeout: 15000});
    await p.evaluate(() => showTab('sensors'));
    await wait(900);
    const look = () => p.evaluate(() => {
      const sec = document.getElementById('smoke-section');
      const cards = Array.from(document.querySelectorAll('#sensor-cards .dev'));
      const card = (n) => cards.find((c) => (c.querySelector('.name') || {}).textContent.indexOf(n) >= 0);
      const one = (n) => {
        const c = card(n);
        if (!c) return null;
        const btn = (t) => Array.from(c.querySelectorAll('.smk-acts button')).find((x) => x.textContent === t);
        return {smk: !!c.querySelector('.smk'), cls: (c.querySelector('.smk') || {}).className || '',
          state: (c.querySelector('.smk-state') || {}).textContent || '', sub: (c.querySelector('.smk-sub') || {}).textContent || '',
          icon: (c.querySelector('.dev-ic') || {}).textContent || '',
          facts: Array.from(c.querySelectorAll('.smk-fact')).map((f) => f.querySelector('.l').textContent + '=' + f.querySelector('.v').textContent),
          test: btn('Self-test') ? !btn('Self-test').disabled : null, mute: btn('Mute siren') ? !btn('Mute siren').disabled : null,
          sw: Array.from(c.querySelectorAll('.smk-opts .swrow')).map((r) => r.querySelector('.swlbl').textContent + '=' + r.querySelector('input').checked),
          crit: c.classList.contains('crit'), plain: c.querySelectorAll(':scope > .readings > .reading').length};
      };
      return {sec: !!sec && !sec.hidden, alarmSec: !!sec && sec.classList.contains('smk-section-alarm'),
        before: !!sec && sec.nextElementSibling === document.getElementById('sensor-cards'),
        title: sec ? (sec.querySelector('.smk-stitle') || {}).textContent : '', sum: sec ? (sec.querySelector('.smk-ssum') || {}).textContent : '',
        chips: sec ? Array.from(sec.querySelectorAll('.smk-chip')).map((c) => c.querySelector('.smk-cn').textContent + '|' + c.querySelector('.smk-cs').textContent + '|' + c.className) : [],
        all: !!sec && Array.from(sec.querySelectorAll('button')).some((x) => x.textContent === 'Test all'),
        satna: one('Smoke-Satna'), kuch: one('Smoke-Kuchyne'), plyn: one('Plyn-Kotel'), door: one('Dvere-Vchod'),
        kind: (() => { const d = STATE.status.devices.find((x) => x.name === 'Smoke-Satna'); return sensorKind(d, STATE.status).key + '|' + deviceCategory(d); })(),
        overflow: document.documentElement.scrollWidth > window.innerWidth + 1};
    });
    let L = await look();
    ok(L.sec && L.before && L.title === 'Smoke & gas detectors', W + 'a section of their own above the cards: ' + JSON.stringify([L.sec, L.before, L.title]));
    ok(L.kind === 'cat:smoke|smoke', W + 'a kind of its own: ' + L.kind);
    ok(L.chips.length === 3, W + 'three detectors in it: ' + L.chips.join(' / '));
    ok(L.satna && L.satna.smk && L.satna.icon === '\ud83e\uddef', W + 'the detector\'s card and icon: ' + JSON.stringify(L.satna));
    ok(L.satna && L.satna.plain === 0, W + 'no plain readings beside its block');
    ok(L.door && !L.door.smk && L.door.icon === '\ud83d\udeaa', W + 'a door stays a door: ' + JSON.stringify(L.door));
    ok(L.plyn && L.plyn.smk && L.plyn.test === null && L.plyn.mute === null && L.plyn.sw.length === 0, W + 'the gas detector: no buttons it has not got: ' + JSON.stringify(L.plyn));
    ok(!L.overflow, W + 'no sideways scroll');
    if (cfg.phase === 'clear') {
      // the phone comes after the desktop pressed Self-test and Test all: by then both Aqaras have tested
      const untested = vw[2] === 'desktop' ? 2 : 1;
      ok(/^All 3 are clear/.test(L.sum) && new RegExp(untested + ' not tested this month').test(L.sum), W + 'the summary: ' + L.sum);
      ok(!L.alarmSec && L.all, W + 'calm, with Test all');
      ok(L.satna.state === 'Clear' && /no smoke/.test(L.satna.sub) && /smk-clear/.test(L.satna.cls), W + 'clear: ' + L.satna.state + ' / ' + L.satna.sub);
      ok(L.satna.facts.indexOf('density=0dB/m') >= 0 && L.satna.facts.indexOf('power outages=10') >= 0
         && L.satna.facts.some((f) => vw[2] === 'desktop' ? f === 'tested=never' : /^tested=\d+ s ago$/.test(f)),
         W + 'its facts: ' + L.satna.facts.join(', '));
      ok(L.kuch.facts.some((f) => /^tested=\d+ s ago$/.test(f)), W + 'a tested one says when: ' + L.kuch.facts.join(', '));
      ok(L.satna.test === true && L.satna.mute === false, W + 'Self-test yes, Mute only in an alarm: ' + [L.satna.test, L.satna.mute]);
      ok(L.satna.sw.join() === 'Green blink every minute=false,Linkage alarm=true', W + 'its two settings: ' + L.satna.sw.join());
      ok(!L.satna.crit, W + 'not red');
      await p.screenshot({path: path.join(cfg.shots, 'clear-' + vw[2] + '.png'), fullPage: vw[2] === 'phone'});
      if (vw[2] === 'desktop') {
        // a self-test, the green blink, then Test all
        await p.evaluate(() => {
          const c = Array.from(document.querySelectorAll('#sensor-cards .dev')).find((x) => x.querySelector('.name').textContent.indexOf('Smoke-Satna') >= 0);
          Array.from(c.querySelectorAll('.smk-acts button')).find((x) => x.textContent === 'Self-test').click();
        });
        await wait(1500);
        await p.evaluate(() => {
          const c = Array.from(document.querySelectorAll('#sensor-cards .dev')).find((x) => x.querySelector('.name').textContent.indexOf('Smoke-Satna') >= 0);
          c.querySelector('.smk-opts .swrow label.sw').click();
        });
        await wait(1500);
        await p.evaluate(() => Array.from(document.querySelectorAll('#smoke-section button')).find((x) => x.textContent === 'Test all').click());
        await wait(6500);
        const toast = await p.evaluate(() => Array.from(document.querySelectorAll('.toast, #toast, .toasts > *')).map((t) => t.textContent).join(' | '));
        ok(!/not connected|did not take|refused|unknown target/i.test(toast), W + 'no refusal: ' + toast);
        await p.evaluate(() => tick(true));
        await wait(1500);
        L = await look();
        ok(L.satna.facts.some((f) => /^tested=\d+ s ago$/.test(f)), W + 'its self-test now said: ' + L.satna.facts.join(', '));
      }
    } else {
      ok(L.alarmSec && /^ALARM: Smoke-Kuchyne/.test(L.sum), W + 'the section in alarm: ' + L.sum);
      ok(/^Smoke-Kuchyne\|SMOKE/.test(L.chips[0]) && /smk-alarm/.test(L.chips[0]), W + 'the alarm first: ' + L.chips.join(' / '));
      ok(L.kuch.state === 'SMOKE' && /smk-alarm/.test(L.kuch.cls) && L.kuch.crit, W + 'its card red: ' + JSON.stringify([L.kuch.state, L.kuch.cls, L.kuch.crit]));
      ok(L.kuch.facts.indexOf('density=0.31dB/m') >= 0, W + 'the density: ' + L.kuch.facts.join(', '));
      ok(L.kuch.mute === true && L.kuch.test === false, W + 'Mute siren now, no self-test during it: ' + [L.kuch.mute, L.kuch.test]);
      ok(L.satna.state === 'Clear', W + 'the other one still clear');
      await p.screenshot({path: path.join(cfg.shots, 'alarm-' + vw[2] + '.png'), fullPage: vw[2] === 'phone'});
      if (vw[2] === 'desktop') {
        await p.evaluate(() => {
          const c = Array.from(document.querySelectorAll('#sensor-cards .dev')).find((x) => x.querySelector('.name').textContent.indexOf('Smoke-Kuchyne') >= 0);
          Array.from(c.querySelectorAll('.smk-acts button')).find((x) => x.textContent === 'Mute siren').click();
        });
        await wait(1500);
      }
    }
    ok(!errors.length, W + 'page errors: ' + errors.join(' | '));
    await ctx.close();
  }
  await b.close();
  console.log(JSON.stringify(out));
  process.exit(0);
})().catch((e) => { out.bad.push('crashed: ' + String(e).slice(0, 300)); console.log(JSON.stringify(out)); process.exit(0); });
