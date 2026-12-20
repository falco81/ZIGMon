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
    ok(unknown >= 1 && unknown < 8, W + 'only the devices not known: ' + unknown);
    // (1.5.6) a device ZIGMon names by its short address is known: not under Not known
    ok(!/Temp-Venek/.test(await p.evaluate(() => Array.from(document.querySelectorAll('.rs-dev')).map((c) => c.innerText).join('|'))),
      W + 'Not known: no device of ZIGMon\'s list');
    // (1.5.6) the networks around: yours first and marked, a neighbour's by its channel; a click shows its devices only
    const nets = await p.evaluate(() => Array.from(document.querySelectorAll('.zb-net')).map((r) => r.innerText.replace(/\s+/g, ' ')));
    ok(nets.length === 4 && /PAN 0x1a62\s*yours/.test(nets[0]) && !nets.some((t) => /now ago/.test(t)) && nets.some((t) => /PAN 0x5a5a/.test(t) && /Channel 20 · 2 devices/.test(t)),
      W + 'Networks around: ' + JSON.stringify(nets));
    // (1.7.0) a Thread network says so, and its device (by its long address only) is listed under its IEEE address
    ok(nets.some((t) => /PAN 0xf920\s*Thread/.test(t) && /Channel 25 · 1 device\b/.test(t)) && nets.some((t) => /PAN 0x5a5a\s*Zigbee/.test(t)),
      W + 'the networks\' kind: ' + JSON.stringify(nets));
    const tdev = await p.evaluate(() => (document.querySelector('.rs-tile') ? Array.from(document.querySelectorAll('.rs-tile')).map((t) => t.innerText).join('|') : ''));
    ok(/in other networks/.test(tdev), W + 'the Devices tile: the other networks\' devices counted apart: ' + tdev);
    ok(/Surveyed .* ago|surveyed/.test(await p.evaluate(() => (document.querySelector('.zb-survey') || {}).textContent || '')), W + 'the survey line');
    ok(await p.evaluate(() => { const r = Array.from(document.querySelectorAll('.zb-net')).find((x) => /0x5a5a/.test(x.innerText)); if (r) r.click(); return !!r; }), W + 'a neighbour network picked');
    await wait(300);
    const picked = await p.evaluate(() => ({cards: Array.from(document.querySelectorAll('.rs-dev')).map((c) => c.innerText),
      chip: (document.querySelector('.zb-netchip:not([hidden])') || {}).textContent || '', sel: document.querySelectorAll('.zb-net.sel').length}));
    ok(picked.cards.length === 2 && picked.cards.every((t) => /PAN 0x5a5a · ch 20/.test(t)) && /Network PAN 0x5a5a · channel 20/.test(picked.chip) && picked.sel === 1,
      W + 'its devices only, the chip says which: ' + JSON.stringify({n: picked.cards.length, chip: picked.chip, sel: picked.sel}));
    await p.screenshot({path: cfg.shots + '/subs-zbmon-network-' + vw[2] + '.png', fullPage: true});
    await wide('a network picked');
    ok(await p.evaluate(() => { const b = document.querySelector('.zb-netchip .icon-btn'); if (b) b.click(); return !!b; }), W + 'the chip clears it');
    await wait(300);
    ok(await p.evaluate(() => document.querySelectorAll('.zb-net.sel').length === 0 && document.querySelector('.zb-netchip').hidden), W + 'every network again');
    ok(await click(p, 'Survey now'), W + 'Survey now');
    await wait(400);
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
    // (1.5.4) names from ZIGMon, never a broken one; a device's own page of what was heard
    const cardsTxt = await p.evaluate(() => Array.from(document.querySelectorAll('.rs-dev')).map((c) => c.innerText));
    ok(!cardsTxt.some((t) => /\uFFFD|Device (?![0j]|[0-9a-f]{2}(:[0-9a-f]{2}){7})/.test(t)),   // (1.7.0) or its IEEE address (long only)
       W + 'no broken device name: ' + JSON.stringify(cardsTxt.map((t) => t.split('\n')[0])));
    ok(cardsTxt.some((t) => /PIR-Chodba/.test(t) && /ZIGMon/.test(t)), W + 'a name from ZIGMon, marked so');
    ok(cardsTxt.some((t) => /Temp-Venek/.test(t) && /a4:c1:38:00:00:00:6a:10 \(ZIGMon\)/.test(t)), W + 'paired by its short address: ZIGMon\'s IEEE, marked so');
    const zt = await p.evaluate(() => { const c = Array.from(document.querySelectorAll('.rs-dev')).find((x) => /PIR-Chodba/.test(x.innerText)); const t = c && c.querySelector('input.toggle'); return t ? [t.disabled, t.checked] : null; });
    ok(zt && zt[0] && zt[1], W + 'on ZIGMon\'s list: known, its switch does not move: ' + JSON.stringify(zt));
    // (1.6.5) one ZIGMon knows by its short address, its IEEE address not heard yet: its switch is there too
    const zv = await p.evaluate(() => { const c = Array.from(document.querySelectorAll('.rs-dev')).find((x) => /Temp-Venek/.test(x.innerText)); const t = c && c.querySelector('input.toggle'); return t ? [t.disabled, t.checked, /In ZIGMon/.test(c.innerText)] : null; });
    ok(zv && zv[0] && zv[1] && zv[2], W + 'known by its short address: In ZIGMon, its switch on and fixed: ' + JSON.stringify(zv));
    for (const [who, want] of [['Hall plug', ['The last 30 minutes', 'Frames', 'Network layer', 'Its links', 'Room to join it', 'Passed on for others']],
                               ['Bedroom sensor', ['Parent', 'Hall plug', 'Power', 'a battery', 'asleep between polls', 'Frame counter']]]) {
      ok(await p.evaluate((n) => { const c = Array.from(document.querySelectorAll('.rs-dev')).find((x) => x.innerText.includes(n)); if (c) c.click(); return !!c; }, who), W + who + ': its card opens');
      await p.waitForFunction(() => document.querySelector('#sheet .panel.zd .zd-body .zd-box'), null, {timeout: 6000}).catch(() => {});
      await wait(400);
      const zd = await p.evaluate(() => { const pn = document.querySelector('#sheet .panel.zd'); return pn ? {t: pn.innerText, bars: pn.querySelectorAll('.zd-min rect').length,
        line: !!pn.querySelector('.zd-min path'), w: pn.scrollWidth - pn.clientWidth} : null; });
      ok(zd && want.every((x) => zd.t.includes(x)), W + who + ': its page has ' + want.join(', ') + (zd ? '' : ' (no page)') + (zd ? ' - missing: ' + want.filter((x) => !zd.t.includes(x)).join(', ') : ''));
      ok(zd && zd.bars >= 10 && zd.line, W + who + ': the 30 minutes drawn (bars and the signal)');
      ok(zd && /heard on the air/.test(zd.t) && zd.w <= 1, W + who + ': says it is all heard, fits its sheet');
      await p.screenshot({path: cfg.shots + '/subs-zbmon-detail-' + who.replace(/ /g, '-') + '-' + vw[2] + '.png'});
      await wide('the device page');
      await p.keyboard.press('Escape');
      await wait(300);
    }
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
    // (1.5.4) Bluetooth long range and the Zigbee monitor / Green Power cannot run together
    await p.goto(cfg.base + '/#/m/efr32radio');
    await p.waitForFunction(() => document.querySelectorAll('.sub-card').length === 6, null, {timeout: 10000});
    await wait(300);
    const lr = await p.evaluate(() => { const c = document.querySelector('.sub-card[href="#/m/blelr"]'); return c ? {clash: c.classList.contains('clash'), t: c.innerText} : null; });
    ok(lr && lr.clash && /Waiting: Zigbee monitor has the receiver/.test(lr.t), W + 'both on from before: Bluetooth long range waits, its card says so: ' + JSON.stringify(lr));
    const post = (path, body) => p.evaluate(([a, b]) => fetch(a, {method: 'POST', headers: {'Content-Type': 'application/json', 'X-CSRF': 'c'.repeat(32)}, body: b}).then((x) => x.status), [path, body]);
    await post('/api/m/blelr/enabled', '{"enabled":false}');
    ok(await post('/api/m/blelr/enabled', '{"enabled":true}') === 409, W + 'switched on again beside the monitor: refused');
    await p.goto(cfg.base + '/#/m/blelr');
    await p.waitForFunction(() => document.querySelector('.mod-switch'), null, {timeout: 10000});
    await wait(500);
    const bs = await p.evaluate(() => ({dis: document.querySelector('.mod-switch input.toggle').disabled, t: document.querySelector('.mod-switch').innerText}));
    ok(bs.dis && /Cannot run with Zigbee monitor/.test(bs.t), W + 'its switch rests and says with which: ' + bs.t.slice(0, 160));
    await p.screenshot({path: cfg.shots + '/subs-clash-' + vw[2] + '.png'});
    await post('/api/m/zbmon/enabled', '{"enabled":false}');
    await post('/api/m/gpower/enabled', '{"enabled":false}');
    ok(await post('/api/m/blelr/enabled', '{"enabled":true}') === 200, W + 'with the monitor and Green Power off: it runs');
    ok(await post('/api/m/zbmon/enabled', '{"enabled":true}') === 409, W + 'and now the monitor is refused beside it');
    await post('/api/m/blelr/enabled', '{"enabled":false}');
    await post('/api/m/zbmon/enabled', '{"enabled":true}');
    await post('/api/m/gpower/enabled', '{"enabled":true}');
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
    await p.evaluate(() => fetch('/api/m/blelr/settings', {method: 'POST', headers: {'Content-Type': 'application/json', 'X-CSRF': 'c'.repeat(32)},
      body: '{"enabled":true}'}));   // the mock's own way back to "both on from before"
    ok(!errors.length, W + 'page errors: ' + errors.join(' | '));
    await ctx.close();
  }
  await b.close();
  console.log(JSON.stringify(out));
})().catch((e) => { out.bad.push('script: ' + String(e).slice(0, 500)); console.log(JSON.stringify(out)); process.exit(0); });
