// The page half of test/esp32_radiosub_ui.py: the EFR32 radio's submodules (firmware 1.5.0) as the gateway serves them -
// the menu under EFR32 radio, its cards, the switch that needs the parent, every submodule's page and its main controls,
// at a desktop's width and a phone's, screenshots into cfg.shots. Prints one JSON line: {bad: [...], said: [...], checked: n}.
const { chromium } = require('playwright');
const fs = require('fs');
const cfg = JSON.parse(process.env.H_CFG);
const out = {bad: [], said: [], checked: 0};
const ok = (cond, what) => { out.checked++; if (!cond) out.bad.push(what); return cond; };
const wait = (ms) => new Promise((r) => setTimeout(r, ms));
fs.mkdirSync(cfg.shots, {recursive: true});
const click = (p, t) => p.evaluate((t) => {
  const b = Array.from(document.querySelectorAll('button')).find((x) => x.textContent.trim() === t);
  if (b) b.click();
  return !!b;
}, t);
const SUBS = ['zbmon', 'rfguard', 'gpower', 'blelr', 'radiohist', 'rangetest'];
const NAMES = {zbmon: 'Zigbee monitor', rfguard: 'Interference guard', gpower: 'Green Power switches', blelr: 'Bluetooth long range',
               radiohist: 'Radio history', rangetest: 'Range test'};

(async () => {
  const b = await chromium.launch();
  for (const vw of [[1440, 1000, 'desktop'], [390, 860, 'phone']]) {
    const ctx = await b.newContext({viewport: {width: vw[0], height: vw[1]}, colorScheme: 'dark', acceptDownloads: true});
    const p = await ctx.newPage();
    const errors = [];
    p.on('pageerror', (e) => errors.push(String(e).slice(0, 300)));
    p.on('console', (m) => { if (m.type() === 'error' && !/409|400/.test(m.text())) errors.push(m.text().slice(0, 300)); });
    const W = vw[2] + ': ';
    const wide = async (what) => {
      const w = await p.evaluate(() => document.documentElement.scrollWidth - window.innerWidth);
      ok(w <= 0, W + what + ': nothing wider than the window (' + w + ')');
    };
    // the menu
    await p.goto(cfg.base + '/#/m/efr32radio');
    await p.waitForFunction(() => /Submodules/i.test(document.body.innerText), null, {timeout: 15000});
    await wait(500);
    const nav = await p.evaluate(() => Array.from(document.querySelectorAll('#nav a')).map((a) => [a.dataset.route, a.classList.contains('sub'), getComputedStyle(a).display]));
    const iEfr = nav.findIndex((x) => x[0] === '/m/efr32radio');
    ok(iEfr >= 0, W + 'EFR32 radio in the menu');
    const after = nav.slice(iEfr + 1, iEfr + 1 + SUBS.length);
    ok(after.length === SUBS.length && after.every((x) => x[1] && SUBS.includes(x[0].slice(3))), W + 'the submodules right under EFR32 radio: ' + JSON.stringify(after.map((x) => x[0])));
    ok(!nav.some((x) => !x[1] && SUBS.includes(x[0].slice(3))), W + 'no submodule at the top level');
    if (vw[2] === 'phone') ok(after.every((x) => x[2] === 'none'), W + 'on the phone the submodules are reached from EFR32 radio\'s page');
    else ok(after.every((x) => x[2] !== 'none'), W + 'on the desktop they are in the menu');
    // EFR32 radio's page: a card per submodule, each with its switch
    const cards = await p.evaluate(() => Array.from(document.querySelectorAll('.sub-card')).map((c) => [c.getAttribute('href'), !!c.querySelector('input.toggle'), c.textContent]));
    ok(cards.length === SUBS.length && cards.every((c) => c[1]), W + 'six submodule cards with a switch each: ' + cards.length);
    ok(cards.some((c) => /Zigbee monitor/.test(c[2]) && /Channel 15/.test(c[2])), W + 'a card says how its submodule is');
    await p.screenshot({path: cfg.shots + '/subs-efr32-' + vw[2] + '.png'});
    // each page: drawn, its way back, no error
    for (const id of SUBS) {
      await p.goto(cfg.base + '/#/m/' + id);
      await p.waitForFunction((n) => document.title.startsWith(n), NAMES[id], {timeout: 10000}).catch(() => {});
      await wait(900);
      const t = await p.evaluate(() => ({title: document.title, crumb: (document.querySelector('#title a.crumb') || {}).getAttribute ? document.querySelector('#title a.crumb').getAttribute('href') : null,
        hero: !!document.querySelector('.rs-hero, .card'), text: document.body.innerText}));
      ok(t.title.startsWith(NAMES[id]), W + id + ': its page (' + t.title + ')');
      ok(t.crumb === '#/m/efr32radio', W + id + ': its way back to EFR32 radio');
      ok(t.hero && /is on/.test(t.text), W + id + ': drawn, with its switch');
      if (vw[2] !== 'phone') {
        // (1.5.0) the long menu scrolls in the sidebar: the page's own item is in sight, above the footer
        const vis = await p.evaluate(() => {
          const a = document.querySelector('#nav a.on'), f = document.querySelector('.side-foot'), n = document.querySelector('#nav');
          if (!a || !f) return 'missing';
          const r = a.getBoundingClientRect(), fr = f.getBoundingClientRect(), nr = n.getBoundingClientRect();
          return r.top >= nr.top - 1 && r.bottom <= nr.bottom + 1 && nr.bottom <= fr.top + 1 && r.bottom <= window.innerHeight ? 'ok' : JSON.stringify([r.top, r.bottom, nr.bottom, fr.top]);
        });
        ok(vis === 'ok', W + id + ': its menu item in sight, not under the footer (' + vis + ')');
      }
      await p.screenshot({path: cfg.shots + '/subs-' + id + '-' + vw[2] + '.png', fullPage: true});
      await wide(id);
    }
    // the Zigbee monitor: an unknown device made known, the devices filtered, a name given, the capture
    await p.goto(cfg.base + '/#/m/zbmon');
    await p.waitForFunction(() => /It is mine/.test(document.body.innerText), null, {timeout: 10000});
    ok(await click(p, 'It is mine'), W + 'It is mine');
    await wait(500);
    ok(await click(p, 'Not known'), W + 'the Not known filter');
    await wait(300);
    const unknown = await p.evaluate(() => document.querySelectorAll('.rs-dev').length);
    ok(unknown >= 1 && unknown < 7, W + 'only the devices not known: ' + unknown);
    await click(p, 'All');
    await wait(300);
    ok(await p.evaluate(() => { const b = document.querySelector('.rs-dev .icon-btn'); if (b) b.click(); return !!b; }), W + 'a device\'s name button');
    await p.waitForFunction(() => document.querySelector('#sheet input'), null, {timeout: 3000});
    await p.fill('#sheet input', 'Porch light');
    ok(await click(p, 'Save'), W + 'Save its name');
    await p.waitForFunction(() => /Porch light/.test(document.body.innerText), null, {timeout: 5000}).catch(() => {});
    ok(/Porch light/.test(await p.evaluate(() => document.body.innerText)), W + 'the device shows its new name');
    const [dl] = await Promise.all([p.waitForEvent('download', {timeout: 8000}).catch(() => null), click(p, 'Capture (pcap)')]);
    ok(dl && /\.pcap$/.test(dl.suggestedFilename()), W + 'the capture downloads as .pcap');
    // Green Power: pairing, Add by SrcID (a bad one refused; the key gone from the page after)
    await p.goto(cfg.base + '/#/m/gpower');
    await p.waitForFunction(() => /Hall switch/.test(document.body.innerText), null, {timeout: 10000});
    ok(await click(p, 'Pair a switch'), W + 'Pair a switch');
    await p.waitForFunction(() => /Stop pairing/.test(document.body.innerText), null, {timeout: 5000}).catch(() => {});
    ok(/Pairing: press or hold/.test(await p.evaluate(() => document.body.innerText)), W + 'pairing says what to do');
    ok(await click(p, 'Stop pairing'), W + 'Stop pairing');
    await wait(400);
    ok(await click(p, 'Add by SrcID'), W + 'Add by SrcID');
    await p.waitForFunction(() => document.querySelectorAll('#sheet input').length >= 3, null, {timeout: 3000});
    const ins = await p.$$('#sheet input');
    await ins[0].fill('00000000');
    await ins[2].fill('000102030405060708090a0b0c0d0e0f');
    await p.click('#sheet button.primary');
    ok(true, W + 'Add (a bad SrcID)');
    await wait(500);
    ok(/not 00000000/.test(await p.evaluate(() => document.body.innerText)), W + 'SrcID 00000000 refused');
    ok(await p.evaluate(() => document.querySelectorAll('#sheet input')[2].value) === '', W + 'the key gone from the page after it was sent');
    await ins[0].fill('0a0b0c0d');
    await ins[1].fill('Desk switch');
    await ins[2].fill('000102030405060708090a0b0c0d0e0f');
    await p.click('#sheet button.primary');
    ok(true, W + 'Add');
    await p.waitForFunction(() => /Desk switch/.test(document.body.innerText), null, {timeout: 5000}).catch(() => {});
    ok(/Desk switch/.test(await p.evaluate(() => document.body.innerText)), W + 'the switch added shows');
    ok(!/000102030405060708090a0b0c0d0e0f/.test(await p.evaluate(() => document.body.innerHTML)), W + 'no key on the page');
    // the range test: a run, the gauges and the answered share
    await p.goto(cfg.base + '/#/m/rangetest');
    await p.waitForFunction(() => document.querySelector('.rt-form input.mono'), null, {timeout: 10000});
    await p.fill('.rt-form input.mono', '7b20aa01');
    await p.fill('.rt-form input[type=number]', '15');
    await p.click('button:has-text("Run the test")');   // a real click: the focus leaves the field (the page waits while one is typed in)
    ok(true, W + 'Run the test');
    await p.waitForFunction(() => /of 1[0-9] probes|of 15 probes/.test(document.body.innerText), null, {timeout: 12000}).catch(() => {});
    const rt = await p.evaluate(() => ({t: document.body.innerText, g: Array.from(document.querySelectorAll('.rt-val')).map((x) => x.textContent)}));
    ok(/of \d+ probes/.test(rt.t) && rt.g.every((v) => /-\d+/.test(v)), W + 'the run shows answers and both gauges: ' + JSON.stringify(rt.g));
    await p.screenshot({path: cfg.shots + '/subs-rangetest-run-' + vw[2] + '.png', fullPage: true});
    // the history: another span, the CSV
    await p.goto(cfg.base + '/#/m/radiohist');
    await p.waitForFunction(() => document.querySelector('.rh-plot canvas'), null, {timeout: 10000});
    ok(await click(p, '24h'), W + 'the 24h span');
    await wait(700);
    ok(await p.evaluate(() => Array.from(document.querySelectorAll('.seg button.on')).some((x) => x.textContent === '24h')), W + '24h chosen');
    const [csv] = await Promise.all([p.waitForEvent('download', {timeout: 8000}).catch(() => null), click(p, 'CSV')]);
    ok(csv && /\.csv$/.test(csv.suggestedFilename()), W + 'the history downloads as CSV');
    if (csv) {
      const text = fs.readFileSync(await csv.path(), 'utf8');
      ok(/^time,temp_c,floor_dbm,ble_per_min/.test(text) && text.split('\n').length > 100, W + 'the CSV has its columns and rows');
    }
    // the guard: its state in words
    await p.goto(cfg.base + '/#/m/rfguard');
    await p.waitForFunction(() => /Interference on channel 15/.test(document.body.innerText), null, {timeout: 10000}).catch(() => {});
    ok(/Interference on channel 15/.test(await p.evaluate(() => document.body.innerText)), W + 'the guard says interference on 15');
    ok(await p.evaluate(() => document.querySelectorAll('.rg-ch').length) === 16, W + 'all 16 channels compared');
    // EFR32 radio off: a submodule cannot be switched on
    await p.goto(cfg.base + '/#/m/efr32radio');
    await p.waitForFunction(() => document.querySelector('.mod-switch input.toggle'), null, {timeout: 10000});
    await p.evaluate(() => fetch('/api/m/efr32radio/enabled', {method: 'POST', headers: {'Content-Type': 'application/json', 'X-CSRF': 'c'.repeat(32)}, body: '{"enabled":false}'}));
    await p.evaluate(() => fetch('/api/m/zbmon/enabled', {method: 'POST', headers: {'Content-Type': 'application/json', 'X-CSRF': 'c'.repeat(32)}, body: '{"enabled":false}'}));
    await p.goto(cfg.base + '/#/m/zbmon');
    await p.waitForFunction(() => document.querySelector('.mod-switch'), null, {timeout: 10000});
    await wait(500);
    const sw = await p.evaluate(() => ({dis: document.querySelector('.mod-switch input.toggle').disabled, t: document.querySelector('.mod-switch').textContent}));
    ok(sw.dis && /switch that on first/.test(sw.t), W + 'with EFR32 radio off, the monitor\'s switch is disabled and says why: ' + sw.t.slice(0, 120));
    const r = await p.evaluate(() => fetch('/api/m/zbmon/enabled', {method: 'POST', headers: {'Content-Type': 'application/json', 'X-CSRF': 'c'.repeat(32)}, body: '{"enabled":true}'}).then((x) => x.status));
    ok(r === 409, W + 'and the gateway refuses it: ' + r);
    await p.evaluate(() => fetch('/api/m/efr32radio/enabled', {method: 'POST', headers: {'Content-Type': 'application/json', 'X-CSRF': 'c'.repeat(32)}, body: '{"enabled":true}'}));
    await p.evaluate(() => fetch('/api/m/zbmon/enabled', {method: 'POST', headers: {'Content-Type': 'application/json', 'X-CSRF': 'c'.repeat(32)}, body: '{"enabled":true}'}));
    ok(!errors.length, W + 'page errors: ' + errors.join(' | '));
    await ctx.close();
  }
  await b.close();
  console.log(JSON.stringify(out));
})().catch((e) => { out.bad.push('script: ' + String(e).slice(0, 500)); console.log(JSON.stringify(out)); process.exit(0); });
