// The page half of test/review562_esp32_slzbmax.py: the gateway's web UI (firmware 1.3.0) in the webmock states
// "slzb-max" and "slzb-max-off" (and "app", a generic board), at a desktop's width and a phone's, with screenshots into
// cfg.shots. Prints one JSON line: {bad: [...], said: [...], checked: n}.
const { chromium } = require('playwright');
const fs = require('fs');
const cfg = JSON.parse(process.env.H_CFG);
const out = {bad: [], said: [], checked: 0};
const ok = (cond, what) => { out.checked++; if (!cond) out.bad.push(what); return cond; };
fs.mkdirSync(cfg.shots, {recursive: true});

// the shown text of an element: its visible text nodes, trimmed, one space between
const textOf = (sel) => {
  const e = typeof sel === 'string' ? document.querySelector(sel) : sel;
  if (!e) return '';
  const w = document.createTreeWalker(e, NodeFilter.SHOW_TEXT), parts = [];
  for (let n = w.nextNode(); n; n = w.nextNode()) { const x = n.nodeValue.replace(/\s+/g, ' ').trim(); if (x && n.parentElement.getClientRects().length) parts.push(x); }
  return parts.join(' ');
};

async function shot(p, name) {
  await p.waitForTimeout(250);
  await p.screenshot({path: cfg.shots + '/' + name + '.png', fullPage: true});
}

async function page(b, vw, state, hash, wait) {
  const ctx = await b.newContext({viewport: {width: vw[0], height: vw[1]}, colorScheme: 'dark', acceptDownloads: true});
  const p = await ctx.newPage();
  const errors = [];
  p.on('pageerror', (e) => errors.push(String(e).slice(0, 300)));
  p.on('console', (m) => { if (m.type() === 'error' && !/404/.test(m.text())) errors.push(m.text().slice(0, 300)); });
  await p.goto('http://127.0.0.1:' + cfg.ports[state] + '/' + hash);
  try { await p.waitForSelector(wait, {timeout: 15000}); } catch (e) { ok(false, vw[2] + ' ' + state + ' ' + hash + ': no ' + wait); }
  await p.waitForTimeout(300);
  return {ctx, p, errors};
}

(async () => {
  const b = await chromium.launch();
  for (const vw of [[1440, 1000, 'desktop'], [390, 860, 'phone']]) {
    const W = (s) => vw[2] + ' ' + s + ': ';
    // ---- the LED page on the SLZB: its own LEDs by name, no RGB fields ----
    {
      const {ctx, p, errors} = await page(b, vw, 'slzb-max', '#/m/led', '.board-led');
      const r = await p.evaluate(() => ({
        names: Array.from(document.querySelectorAll('.board-led .ent-name')).map((e) => e.textContent),
        subs: Array.from(document.querySelectorAll('.board-led .ent-sub')).map((e) => e.textContent),
        text: document.body.innerText, overflow: document.documentElement.scrollWidth > window.innerWidth + 1,
        segs: Array.from(document.querySelectorAll('.board-led .seg')).map((s) => Array.from(s.children).map((x) => x.textContent).join('|'))}));
      ok(JSON.stringify(r.names) === JSON.stringify(['LED1 (status)', 'LED2 (link)']), W('led') + 'the board LEDs: ' + r.names);
      ok(/GPIO 46/.test(r.subs[0] || '') && /active low/.test(r.subs[0] || '') && /GPIO 45/.test(r.subs[1] || ''), W('led') + 'pins: ' + r.subs);
      ok(!/WS2812|Test colour|48 on most|38 on some|Brightness/.test(r.text), W('led') + 'RGB things on a board without one');
      ok((r.segs[1] || '').startsWith('Link|Off'), W('led') + 'LED2 modes: ' + r.segs[1]);
      ok(!r.overflow, W('led') + 'wider than the window');
      ok(!errors.length, W('led') + errors.join(' | '));
      await shot(p, vw[2] + '-slzb-led');
      // LED2's mode changes by a command
      await p.click('.board-led:nth-of-type(2) .seg button:nth-child(4)');
      await p.waitForTimeout(400);
      await ctx.close();
    }
    // ---- the generic board's LED page keeps its RGB card ----
    {
      const {ctx, p, errors} = await page(b, vw, 'app', '#/m/led', '.led-dot');
      const r = await p.evaluate(() => ({t: document.body.innerText, board: !!document.querySelector('.board-led')}));
      ok(/RGB \(WS2812\)/.test(r.t) && !r.board, W('led generic') + 'the RGB card');
      ok(!errors.length, W('led generic') + errors.join(' | '));
      await ctx.close();
    }
    // ---- the sensors: Shelly BLU, binary sensors, a button's last press, a key, the radio at 100 % ----
    {
      const {ctx, p, errors} = await page(b, vw, 'slzb-max', '#/m/blesense', '.sensor-card');
      const r = await p.evaluate(() => ({
        cards: Array.from(document.querySelectorAll('.sensor-card')).map((c) => c.innerText.replace(/\s+/g, ' ')),
        scan: (document.querySelector('.scan-line') || {}).innerText || '',
        overflow: document.documentElement.scrollWidth > window.innerWidth + 1}));
      ok(/radio 100 % \(Ethernet\)/.test(r.scan), W('sensors') + 'the duty: ' + r.scan);
      ok(r.cards.some((c) => /Shelly BLU H&T/.test(c) && /key/.test(c)), W('sensors') + 'the H&T with its key');
      ok(r.cards.some((c) => /Shelly BLU Motion/.test(c) && /Motion on/i.test(c)), W('sensors') + 'the motion sensor');
      ok(r.cards.some((c) => /Wall Switch 4/.test(c) && /Button 3 double press/i.test(c)), W('sensors') + 'the last press');
      ok(!r.overflow, W('sensors') + 'wider than the window');
      await shot(p, vw[2] + '-slzb-sensors');
      // Find sensors: the Shelly names, one to add with its key
      await p.click('button.primary:has-text("Find sensors")');
      await p.waitForSelector('.learn-list .bt-row', {timeout: 15000});
      await p.waitForTimeout(6500);
      const l = await p.evaluate(() => Array.from(document.querySelectorAll('.learn-list .bt-row')).map((x) => x.innerText.replace(/\s+/g, ' ')));
      ok(l.some((x) => /SBHT-003C/.test(x) && /Shelly BLU H&T/.test(x)), W('find sensors') + 'the H&T by its name: ' + l.join(' / '));
      ok(l.some((x) => /SBDW-002C/.test(x) && /Add with key/.test(x)), W('find sensors') + 'the encrypted one to add with its key');
      await shot(p, vw[2] + '-slzb-find-sensors');
      await p.click('.learn-list .bt-row button:has-text("Add with key")');
      await p.waitForSelector('input[data-key="key"], input[type="password"]', {timeout: 5000}).catch(() => ok(false, W('find sensors') + 'no key field'));
      await shot(p, vw[2] + '-slzb-add-with-key');
      ok(!errors.length, W('sensors') + errors.join(' | '));
      await ctx.close();
    }
    // ---- the board button and health: generic module pages ----
    for (const [mid, want] of [['button', /Gateway button/], ['health', /Gateway chip temperature/]]) {
      const {ctx, p, errors} = await page(b, vw, 'slzb-max', '#/m/' + mid, 'main .card');
      const t = await p.evaluate(() => document.body.innerText);
      ok(want.test(t), W(mid) + 'its entity');
      if (mid === 'button') ok(/Restart on a 10 s hold/.test(t) && /Factory reset on a 20 s hold/.test(t), W(mid) + 'the hold settings');
      ok(!errors.length, W(mid) + errors.join(' | '));
      ok(!(await p.evaluate(() => document.documentElement.scrollWidth > window.innerWidth + 1)), W(mid) + 'wider than the window');
      await shot(p, vw[2] + '-slzb-' + mid);
      await ctx.close();
    }
    // ---- the System page: the Storage card (DIO, the data partition, downloads), the core dump ----
    for (const state of ['slzb-max', 'slzb-max-off']) {
      const {ctx, p, errors} = await page(b, vw, state, '#/system', '.st-card');
      await p.evaluate(() => { const t = document.querySelector('.st-table'); if (t) t.open = true; });
      const r = await p.evaluate((textOfSrc) => {
        const textOf = eval('(' + textOfSrc + ')');
        return {head: textOf('.st-card h2'), data: textOf('.st-data'), backup: textOf('.st-backup'), cd: textOf('.cd-card'),
          dls: document.querySelectorAll('.st-dl').length, rows: document.querySelectorAll('.st-table tbody tr').length,
          overflow: document.documentElement.scrollWidth > window.innerWidth + 1,
          tableFits: (() => { const w = document.querySelector('.st-tw'); return w.scrollWidth <= w.clientWidth + 1; })()};
      }, textOf.toString());
      ok(/16 MB flash · DIO 80 MHz/.test(r.head), W(state) + 'the flash as the bootloader set it: ' + r.head);
      ok(r.dls === r.rows && r.rows === 6, W(state) + 'a download per partition: ' + r.dls + '/' + r.rows);
      ok(/Full flash backup/.test(r.backup) && /Without NVS/.test(r.backup), W(state) + 'the backup: ' + r.backup);
      if (state === 'slzb-max') {
        ok(/spiffs · LittleFS/.test(r.data) && /37 waiting/.test(r.data) && /away/.test(r.data), W(state) + 'the data partition: ' + r.data);
        ok(/LoadProhibited/.test(r.cd) && /Another firmware/.test(r.cd) && /0x42019a79/.test(r.cd), W(state) + 'the core dump: ' + r.cd);
      } else {
        ok(/Use the data partition/.test(r.data) && /Not used/.test(r.data), W(state) + 'the data partition off: ' + r.data);
      }
      ok(!r.overflow, W(state) + 'the System page is wider than the window');
      ok(r.tableFits, W(state) + 'the partition table is wider than the card');
      ok(!errors.length, W(state) + errors.join(' | '));
      await shot(p, vw[2] + '-' + state + '-system');
      if (state === 'slzb-max-off' && vw[2] === 'desktop') {
        // switching it on: the typed confirm
        await p.click('.st-data button:has-text("Use the data partition")');
        await p.waitForSelector('#sheet input');
        const dis = await p.evaluate(() => document.querySelector('#sheet button.danger').disabled);
        await p.fill('#sheet input', 'erase');
        const en = await p.evaluate(() => document.querySelector('#sheet button.danger').disabled);
        ok(dis && !en, W(state) + 'the erase confirm');
        await shot(p, vw[2] + '-slzb-datafs-confirm');
        await p.click('#sheet button.danger');
        await p.waitForTimeout(600);
        // back as it was, for the phone's turn
        await p.evaluate(() => fetch('/api/system/datafs', {method: 'POST', headers: {'Content-Type': 'application/json'}, body: JSON.stringify({enabled: false})}));
      }
      if (state === 'slzb-max' && vw[2] === 'desktop') {
        // downloads: a partition (no password), the whole flash (the password), names
        const [d1] = await Promise.all([p.waitForEvent('download'), p.click('.st-table tbody tr:nth-child(3) .st-dl')]);
        out.said.push('download ' + d1.suggestedFilename());
        ok(d1.suggestedFilename() === 'zigmon-gw-d4e5f6-app0.bin', W(state) + 'the partition app0: ' + d1.suggestedFilename());
        const [d2] = await Promise.all([p.waitForEvent('download'), p.click('.st-table tbody tr:nth-child(5) .st-dl')]);
        ok(d2.suggestedFilename() === 'zigmon-gw-d4e5f6-spiffs.bin', W(state) + 'the partition spiffs: ' + d2.suggestedFilename());
        await p.click('.st-backup button:has-text("Without NVS")');
        await p.waitForSelector('#sheet input[type=password]');
        await shot(p, vw[2] + '-slzb-backup-password');
        await p.fill('#sheet input[type=password]', 'wrong one');
        await p.click('#sheet button.primary');
        await p.waitForTimeout(500);
        const toast = await p.evaluate(() => (document.querySelector('.toast') || {}).innerText || '');
        ok(/password/.test(toast), W(state) + 'a wrong password: ' + toast);
        await p.click('.st-backup button:has-text("Without NVS")');
        await p.waitForSelector('#sheet input[type=password]');
        await p.fill('#sheet input[type=password]', cfg.password);
        const [d3] = await Promise.all([p.waitForEvent('download'), p.click('#sheet button.primary')]);
        ok(/^zigmon-gw-d4e5f6-flash-\d{8}-nonvs\.bin$/.test(d3.suggestedFilename()), W(state) + 'the backup: ' + d3.suggestedFilename());
        const path = await d3.path();
        ok(fs.statSync(path).size === 16777216, W(state) + 'the backup is 16 MB: ' + fs.statSync(path).size);
      }
      await ctx.close();
    }
    // ---- the Firmware page: SLZB OS in the other slot ----
    {
      const {ctx, p, errors} = await page(b, vw, 'slzb-max', '#/firmware', '.fw-foreign');
      const t = await p.evaluate((src) => eval('(' + src + ')')('.fw-foreign'), textOf.toString());
      ok(/The other slot holds another firmware \(4\.2 MB\)/.test(t) && /The next update overwrites it/.test(t), W('firmware') + 'the note: ' + t);
      ok(/Boot the other firmware/.test(t) && /Download/.test(t) && /vb01dda1/.test(t), W('firmware') + 'its buttons: ' + t);
      ok(!/Roll back to/.test(t), W('firmware') + 'no rollback onto another firmware');
      if (vw[2] === 'desktop') {
        // the images: ours from the Running card, SLZB OS from the other slot's
        const [i1] = await Promise.all([p.waitForEvent('download'), p.click('.fw-page .grid .card:first-child button:has-text("Download")')]);
        ok(i1.suggestedFilename() === 'ZigmonGateway-1.3.0-slzb-06mg26u-app0.bin', W('firmware') + 'the running image: ' + i1.suggestedFilename());
        ok(fs.statSync(await i1.path()).size === 2310144, W('firmware') + 'the running image\'s size');
        const [i2] = await Promise.all([p.waitForEvent('download'), p.click('.fw-foreign button:has-text("Download")')]);
        ok(i2.suggestedFilename() === 'other-firmware-app1.bin', W('firmware') + 'SLZB OS: ' + i2.suggestedFilename());
        ok(fs.statSync(await i2.path()).size === 4404016, W('firmware') + 'SLZB OS\'s size');
      }
      ok(!errors.length, W('firmware') + errors.join(' | '));
      ok(!(await p.evaluate(() => document.documentElement.scrollWidth > window.innerWidth + 1)), W('firmware') + 'wider than the window');
      await shot(p, vw[2] + '-slzb-firmware');
      await p.click('.fw-foreign button:has-text("Boot the other firmware")');
      await p.waitForSelector('#sheet h2');
      const sheet = await p.evaluate(() => document.querySelector('#sheet').innerText);
      ok(/Boot the other firmware\?/.test(sheet) && /stays in app0/.test(sheet), W('firmware') + 'the confirm: ' + sheet);
      await shot(p, vw[2] + '-slzb-boot-other');
      await ctx.close();
    }
    // ---- the Network page: the "Ethernet only" hint ----
    {
      const {ctx, p, errors} = await page(b, vw, 'slzb-max', '#/net', '.hint-card');
      const t = await p.evaluate(() => document.querySelector('.hint-card').innerText);
      ok(/held for 1 h 30 min|held for 1h 30m|held for/.test(t) && /Ethernet only/.test(t), W('net') + 'the hint: ' + t);
      ok(!errors.length, W('net') + errors.join(' | '));
      ok(!(await p.evaluate(() => document.documentElement.scrollWidth > window.innerWidth + 1)), W('net') + 'wider than the window');
      await shot(p, vw[2] + '-slzb-net-hint');
      await ctx.close();
    }
  }
  await b.close();
  console.log(JSON.stringify(out));
})().catch((e) => { out.bad.push('crashed: ' + e.stack); console.log(JSON.stringify(out)); });
