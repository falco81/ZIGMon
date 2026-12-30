// The page half of test/review597_core2_audio.py: the Core2's Audio page (esp32/tests/webmock.py "core2") - the one
// choice on its head, Test sound on the built-in speaker, the microphone's tests, the restart Bluetooth needs, the
// Bluetooth card without Bluetooth and its scan with it. A desktop and a phone. Prints {bad, checked}.
const { chromium } = require('playwright');
const fs = require('fs');
const cfg = JSON.parse(process.env.H_CFG);
const out = {bad: [], checked: 0};
const ok = (cond, what) => { out.checked++; if (!cond) out.bad.push(what); return cond; };
const wait = (ms) => new Promise((r) => setTimeout(r, ms));
fs.mkdirSync(cfg.shots, {recursive: true});
const post = (p, path, body) => p.evaluate(async ([u, b]) => {
  const s = await (await fetch('/api/session')).json();
  const r = await fetch('/api' + u, {method: 'POST', headers: {'Content-Type': 'application/json', 'X-Gw-Csrf': s.csrf || 'x'}, body: JSON.stringify(b)});
  return r.json();
}, [path, body]);
const look = () => ({
  modes: [...document.querySelectorAll('.au-hero .au-roles button')].map((b) => (b.dataset.mode || 'role:' + b.dataset.role) + (b.classList.contains('on') ? '+' : '')),
  modeText: [...document.querySelectorAll('.au-hero .au-roles button')].map((b) => b.innerText.replace(/\s+/g, ' ').trim()),
  test: (() => { const b = [...document.querySelectorAll('.au-volume button')].find((x) => /Test sound/.test(x.textContent)); return b ? {off: b.disabled, title: b.title} : null; })(),
  mon: (() => { const b = [...document.querySelectorAll('.au-input button')].find((x) => /Test the/.test(x.textContent)); return b ? {off: b.disabled, text: b.textContent.trim(), hidden: b.hidden} : null; })(),
  loop: (() => { const b = document.querySelector('.au-input button[data-act="mic-test"]'); return b ? {off: b.disabled, hidden: b.hidden} : null; })(),
  inNote: (document.querySelector('.au-input .help') || {}).textContent || '',
  level: (document.querySelector('.au-level-v') || {}).textContent || '',
  restart: (() => { const b = document.querySelector('.au-hero button[data-act="bt-restart"]'); return b ? !b.disabled && b.offsetParent !== null : false; })(),
  heroText: (document.querySelector('.au-hero') || {}).innerText || '',
  lastProblem: [...document.querySelectorAll('.au-hero .banner')].map((x) => x.innerText).filter((t) => /Last problem/.test(t)).join(' | '),
  btOff: (() => { const e = document.querySelector('.au-bt .au-bt-off'); return e && !e.hidden ? e.innerText : ''; })(),
  scanShown: (() => { const b = [...document.querySelectorAll('.au-bt button')].find((x) => /Scan/.test(x.textContent)); return !!(b && !b.hidden && b.offsetParent !== null); })(),
  phase: (() => { const e = document.querySelector('.au-scan-phase'); return e && !e.hidden ? e.textContent : ''; })(),
  bar: (() => { const e = document.querySelector('.au-scanbar'); return e && !e.hidden ? {w: parseFloat(e.firstChild.style.width) || 0, names: e.classList.contains('names')} : null; })(),
  found: [...document.querySelectorAll('.au-found .au-dev .au-dev-n')].map((x) => x.textContent),
  hiddenN: (() => { const e = document.querySelector('.au-hidden-n'); return e && !e.hidden ? e.textContent : ''; })(),
  wide: document.documentElement.scrollWidth > window.innerWidth + 1,
});
(async () => {
  const b = await chromium.launch();
  for (const vw of [[1440, 1000, 'desktop'], [390, 844, 'phone']]) {
    const ctx = await b.newContext({viewport: {width: vw[0], height: vw[1]}, deviceScaleFactor: 2});
    const p = await ctx.newPage();
    const errors = [], saves = [], calls = [];
    let down = false, loads = 0;
    p.on('load', () => { loads++; });
    p.on('pageerror', (e) => errors.push(String(e).slice(0, 300)));
    p.on('request', (r) => {
      if (r.method() !== 'POST') return;
      if (/\/api\/m\/audio\/settings$/.test(r.url())) saves.push(JSON.parse(r.postData() || '{}'));
      const m = /\/api\/m\/audio\/x\/([a-z_]+)$/.exec(r.url());
      if (m) calls.push(m[1]);
    });
    // the restart: the gateway away for 3 s, then back with Bluetooth's memory kept (it was wanted at this start)
    await p.route('**/api/system/reboot', (r) => {
      down = true;
      setTimeout(() => { down = false; }, 3000);
      r.continue();   // the mock: Bluetooth's memory kept at this start
    });
    await p.route('**/api/session**', (r) => down ? r.abort('connectionrefused') : r.continue());
    await p.goto(cfg.base + '/#/system', {waitUntil: 'load'});
    await wait(800);
    await post(p, '/m/audio/x/bt_reset', {released: true, running: false});
    await post(p, '/m/audio/x/sd_reset', {});
    await p.goto(cfg.base + '/#/m/audio', {waitUntil: 'load'});
    await p.waitForSelector('.au-hero .au-roles button', {timeout: 15000});
    await wait(900);
    let l = await p.evaluate(look);
    const tag = vw[2] + ': ';
    ok(JSON.stringify(l.modes) === JSON.stringify(['builtin+', 'bluetooth', 'tv', 'off']), tag + 'the four choices, Built-in speaker on: ' + JSON.stringify(l.modes));
    ok(/Built-in speaker/.test(l.modeText[0]) && /Bluetooth speaker/.test(l.modeText[1]) && /Headphones \(TV\)/.test(l.modeText[2]) && /Off/.test(l.modeText[3]), tag + 'their names: ' + JSON.stringify(l.modeText));
    ok(l.test && !l.test.off, tag + 'Test sound enabled with the built-in speaker: ' + JSON.stringify(l.test));
    ok(l.mon && !l.mon.off && /Test the microphone/.test(l.mon.text), tag + 'Test the microphone enabled: ' + JSON.stringify(l.mon));
    ok(l.loop && !l.loop.off && !l.loop.hidden, tag + 'Record 5 s and play it back enabled: ' + JSON.stringify(l.loop));
    ok(/Bluetooth is off/.test(l.btOff) && /Bluetooth speaker/.test(l.btOff) && !l.scanShown, tag + 'the Bluetooth card: off, no Scan: ' + JSON.stringify([l.btOff, l.scanShown]));
    ok(!l.restart && !l.lastProblem, tag + 'no restart, no last problem with the built-in speaker');
    ok(!l.wide, tag + 'nothing wider than the screen');
    await p.screenshot({path: cfg.shots + '/' + vw[2] + '-builtin.png', fullPage: true});
    // Test sound: plays (on the built-in speaker)
    await p.evaluate(() => [...document.querySelectorAll('.au-volume button')].find((x) => /Test sound/.test(x.textContent)).click());
    await wait(700);
    ok(calls.includes('test'), tag + 'Test sound asked the gateway');
    await post(p, '/m/audio/x/stop', {});
    // the microphone test: recording (the level live), then played back
    await p.evaluate(() => document.querySelector('.au-input button[data-act="mic-test"]').click());
    await wait(500);
    l = await p.evaluate(look);
    ok(calls.includes('mic_test'), tag + 'Record 5 s asked the gateway (mic_test)');
    ok(/Recording 5 s/.test(l.inNote) && /dB/.test(l.level), tag + 'recording: said, and its level shown: ' + JSON.stringify([l.inNote, l.level]));
    await wait(2200);
    l = await p.evaluate(look);
    ok(/Playing the recording back/.test(l.inNote), tag + 'then played back: ' + l.inNote);
    await post(p, '/m/audio/x/stop', {});
    // Bluetooth speaker: its memory was given back at the start -> a restart, said once (no cut "Last problem")
    await wait(2500);   // the page sees that nothing plays (else it asks first: also fine, answered below)
    await p.evaluate(() => document.querySelector('.au-hero .au-roles button[data-mode="bluetooth"]').click());
    await wait(500);
    await p.evaluate(() => { const x = [...document.querySelectorAll('.sheet button, [role=dialog] button')].find((e) => /^Switch$/.test(e.textContent.trim())); if (x) x.click(); });
    await wait(1200);
    l = await p.evaluate(look);
    ok(saves.some((s) => s.mode === 'bluetooth' && Object.keys(s).length === 1), tag + 'saved as {mode: bluetooth}: ' + JSON.stringify(saves));
    ok(l.modes[1] === 'bluetooth+', tag + 'Bluetooth speaker on: ' + JSON.stringify(l.modes));
    ok(l.restart && /Bluetooth needs a restart/.test(l.heroText), tag + 'Bluetooth needs a restart, with a Restart button');
    ok(!l.lastProblem, tag + 'no second "Last problem" saying it: ' + l.lastProblem);
    ok(/Bluetooth needs a restart/.test(l.btOff) && !l.scanShown, tag + 'the Bluetooth card says the restart, no Scan: ' + l.btOff);
    ok(l.test && l.test.off, tag + 'Test sound waits for Bluetooth');
    await p.screenshot({path: cfg.shots + '/' + vw[2] + '-restart.png', fullPage: true});
    const before = loads;
    await p.evaluate(() => document.querySelector('.au-hero button[data-act="bt-restart"]').click());
    await wait(500);
    await p.evaluate(() => { const x = [...document.querySelectorAll('.sheet button, [role=dialog] button')].find((e) => /Restart/.test(e.textContent)); if (x) x.click(); });
    await wait(1200);
    ok(/Restarting/.test(await p.evaluate(() => document.body.innerText)), tag + 'the restart: the page waits for the gateway');
    const end = Date.now() + 25000;
    while (Date.now() < end && loads === before) await wait(250);
    ok(loads > before, tag + 'the page reloaded by itself once the gateway was back');
    await p.waitForSelector('.au-hero .au-roles button', {timeout: 15000});
    await wait(1200);
    l = await p.evaluate(look);
    ok(!l.restart && !l.btOff && l.scanShown, tag + 'after the restart: Bluetooth runs, Scan there: ' + JSON.stringify([l.restart, l.btOff, l.scanShown]));
    // the scan: the bar follows the gateway (inquiry, names), late answers still come, the not-audio ones counted
    await p.evaluate(() => [...document.querySelectorAll('.au-bt button')].find((x) => /Scan/.test(x.textContent)).click());
    await wait(1200);
    l = await p.evaluate(look);
    ok(l.bar && !l.bar.names && l.bar.w > 0 && l.bar.w < 90 && /Looking for devices/.test(l.phase), tag + 'the inquiry: ' + JSON.stringify([l.bar, l.phase]));
    await wait(2600);
    l = await p.evaluate(look);
    ok(l.bar && l.bar.names && /Reading names/.test(l.phase), tag + 'then the names: ' + JSON.stringify([l.bar, l.phase]));
    await wait(2800);
    l = await p.evaluate(look);
    ok(!l.bar && !l.phase, tag + 'done: no bar');
    ok(l.found.includes('Kitchen speaker') && l.found.includes('Late soundbar'), tag + 'the audio ones, the late one too: ' + JSON.stringify(l.found));
    ok(!l.found.includes('A phone') && !l.found.includes('PR BT 9E80'), tag + 'a phone and an "other" hidden: ' + JSON.stringify(l.found));
    ok(/2 other devices hidden/.test(l.hiddenN), tag + 'and counted: ' + l.hiddenN);
    await p.screenshot({path: cfg.shots + '/' + vw[2] + '-scan.png', fullPage: true});
    // Off: nothing plays, Bluetooth idle
    await p.evaluate(() => document.querySelector('.au-hero .au-roles button[data-mode="off"]').click());
    await wait(1000);
    l = await p.evaluate(look);
    ok(saves.some((s) => s.mode === 'off') && l.modes[3] === 'off+' && l.test.off, tag + 'Off: saved, Test sound off');
    ok(!errors.length, tag + 'no page errors: ' + errors.join(' | '));
    await post(p, '/m/audio/x/bt_reset', {released: true, running: false});
    await ctx.close();
  }
  await b.close();
  console.log(JSON.stringify(out));
})().catch((e) => { out.bad.push(String(e).slice(0, 400)); console.log(JSON.stringify(out)); process.exit(0); });
