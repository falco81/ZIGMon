// The page half of test/review590_flash_wroom32.py: Flash a new ESP for a classic ESP32 (the WROOM-32 build), with the fake
// USB port and fake esptool.js of test/review581_flash_usb.js (read from there). Prints {bad, said, checked}.
const { chromium } = require('playwright');
const fs = require('fs');
const cfg = JSON.parse(fs.readFileSync(process.env.H_CFG_FILE, 'utf8'));
const out = {bad: [], said: [], checked: 0};
const ok = (cond, what) => { out.checked++; if (!cond) out.bad.push(what); return cond; };
const src = fs.readFileSync(cfg.fake, 'utf8');
const FAKES = src.slice(src.indexOf('const FAKE_SERIAL'), src.indexOf('(async () => {'));
let FAKE_SERIAL, FAKE_ESPTOOL;
eval(FAKES.replace('const FAKE_SERIAL', 'FAKE_SERIAL').replace('const FAKE_ESPTOOL', 'FAKE_ESPTOOL'));
// a classic ESP32: no PSRAM among its features, its own chip name
const ESPTOOL = FAKE_ESPTOOL.replace("['Wi-Fi 6', 'BT 5 (LE)', 'Embedded PSRAM 8MB']", "(C.chip === 'ESP32' ? ['Wi-Fi', 'BT', 'Dual Core', 'VRef calibration in efuse'] : ['Wi-Fi 6', 'BT 5 (LE)', 'Embedded PSRAM 8MB'])");
(async () => {
  const b = await chromium.launch();
  const ctx = await b.newContext({viewport: {width: 1440, height: 1000}, colorScheme: 'dark', deviceScaleFactor: 2, acceptDownloads: true});
  const p = await ctx.newPage();
  const errors = [];
  p.on('pageerror', (e) => errors.push(String(e.stack || e).slice(0, 400)));
  p.setDefaultTimeout(30000);
  const shot = async (name) => { try { fs.mkdirSync(cfg.shots, {recursive: true}); await p.screenshot({path: cfg.shots + '/wroom32-' + name + '.png'}); } catch (e) {} };
  const asked = [];
  await p.route('**/esptool.js*', (r) => r.fulfill({status: 200, contentType: 'application/javascript', body: ESPTOOL}));
  await p.route('**/?api=esp-admin', async (r) => {
    const req = r.request();
    if (req.method() !== 'POST') return r.continue();
    const body = JSON.parse(req.postData() || '{}');
    asked.push(body);
    const j = (x) => r.fulfill({status: 200, contentType: 'application/json', body: JSON.stringify(x)});
    if (body.action === 'fw_flash_builds') return j({ok: true, version: cfg.fw, signed_by: 'zigmon-release-1', builds: cfg.builds});
    if (body.action === 'fw_factory') return j({ok: true, file: 'ZigmonGateway-1.12.0-esp32-wroom32-factory.bin', version: cfg.fw, chip: body.chip,
      board: body.board, size: cfg.factorySize, signed_by: 'zigmon-release-1', data: cfg.factoryB64, sha256: cfg.factorySha});
    return r.continue();
  });
  try {
    await p.addInitScript(FAKE_SERIAL, {fw: cfg.fw, fp: cfg.fp, fpPretty: cfg.fpPretty});
    await p.goto(cfg.base + '/');
    await p.evaluate(async () => fetch('?api=login', {method: 'POST', credentials: 'same-origin',
      headers: {'Content-Type': 'application/json'}, body: JSON.stringify({name: 'owner', password: 'owner pass 12'})}));
    await p.goto(cfg.base + '/?r=1');
    await p.waitForFunction(() => window.STATE && STATE.status, null, {timeout: 20000});
    await p.evaluate(() => { showTab('control'); showControlSection('dev-devices'); });
    await p.waitForFunction(() => typeof flashNewEsp === 'function' && window.__fl, null, {timeout: 20000});
    const again = async (c, until) => {
      await p.evaluate((c) => { Object.assign(window.__fl.C, c); }, c);
      await p.evaluate(() => { const z = document.getElementById('zmodal'); if (z && !z.hidden) closeZModal(); flashNewEsp(); });
      await p.waitForSelector('#zmodal .fl-hero');
      await p.click('#zmodal-foot .btn.primary');
      await p.waitForSelector(until);
    };
    // ---- (5.90.1) an old WROOM-32 DevKit with a CP2102 whose DTR/RTS reset does not reach the bootloader: asked again with no reset ----
    await p.evaluate(() => { window.__fl.modes = []; });
    await again({chip: 'ESP32', flash: '4MB', vid: 0x10c4, resetDeaf: true}, '#zmodal .fl-board');
    const deaf = await p.evaluate(() => ({modes: window.__fl.modes, log: (window.FL && FL.lines || []).join('\n')}));
    ok(JSON.stringify(deaf.modes) === JSON.stringify(['default_reset', 'no_reset']) && /without one/.test(deaf.log),
       'a reset that does not reach the chip: asked again without one: ' + JSON.stringify(deaf.modes) + ' ' + deaf.log.slice(-200));
    await p.evaluate(() => { window.__fl.C.resetDeaf = false; window.__fl.modes = []; });
    // ---- a new classic ESP32, 4 MB ----
    await again({chip: 'ESP32', flash: '4MB', vid: 0x10c4}, '#zmodal .fl-board');
    ok(JSON.stringify(await p.evaluate(() => window.__fl.modes)) === JSON.stringify(['default_reset']), 'a board that resets as usual: asked once');
    const s2 = await p.evaluate(() => ({chip: document.querySelector('#zmodal .fl-chip-t > b').textContent,
      facts: Array.from(document.querySelectorAll('#zmodal .fl-fact')).map((f) => f.textContent),
      feats: Array.from(document.querySelectorAll('#zmodal .fl-feats .esp-tag')).map((f) => f.textContent),
      t: Array.from(document.querySelectorAll('#zmodal .fl-choice[data-target]')).map((x) => x.dataset.target + (x.classList.contains('on') ? '*' : '') + (x.disabled ? '-' : '')),
      words: (document.querySelector('#zmodal .fl-choice[data-target="zigmon"]') || {}).textContent || '',
      boards: Array.from(document.querySelectorAll('#zmodal .fl-board')).map((x) => x.dataset.board + (x.classList.contains('on') ? '*' : '') + (x.querySelector('.fl-guess') ? '!' : '')),
      bname: (document.querySelector('#zmodal .fl-board.on b') || {}).textContent, unsup: !!document.querySelector('#zmodal .fl-unsup'),
      next: !document.querySelector('#zmodal-foot .btn.primary').disabled}));
    ok(s2.chip === 'ESP32' && s2.facts.some((f) => /4MB/.test(f)) && !s2.feats.some((f) => /PSRAM/.test(f)), 'the chip read: ' + JSON.stringify(s2));
    ok(JSON.stringify(s2.t) === JSON.stringify(['zigmon*', 'slzbos', 'own']) && /Bluetooth Classic audio/.test(s2.words), 'ZIGMon\'s build beside SLZB-OS and an own image: ' + JSON.stringify(s2.t) + ' ' + s2.words);
    ok(await p.evaluate(() => window.__fl.baud) === 460800, '(5.90.2) a CP210x bridge: 460800 baud, not 921600: ' + await p.evaluate(() => window.__fl.baud));
    ok(JSON.stringify(s2.boards) === JSON.stringify(['esp32-wroom32*!']) && s2.bname === 'ESP32-WROOM-32 (classic, 4 MB)' && !s2.unsup && s2.next,
       'the WROOM-32 board, likely, 4 MB enough: ' + JSON.stringify(s2));
    await shot('2-board');
    await p.click('#zmodal-foot .btn.primary');
    await p.waitForSelector('#zmodal .fl-choice[data-backup]');
    ok(await p.evaluate(() => document.querySelector('#zmodal .fl-choice.on').dataset.backup === '0'), 'a new ESP: no backup by default');
    await p.click('#zmodal .fl-choice[data-backup="1"]');
    const dl = p.waitForEvent('download');
    await p.click('#zmodal-foot .btn.primary');
    const file = await dl;
    const rd = await p.evaluate(() => window.__fl.read);
    ok(/^esp32-c0ffee581aa1-flash-backup-\d{8}\.bin$/.test(file.suggestedFilename()) && rd && rd.addr === 0 && rd.size === 4 * 1048576,
       'the whole 4 MB backed up: ' + file.suggestedFilename() + ' ' + JSON.stringify(rd));
    await p.waitForSelector('#fl-go');
    ok(/ESP32-WROOM-32 \(classic, 4 MB\)/.test(await p.textContent('#zmodal .fl-sum')), 'ready: the board named');
    await p.click('#fl-go');
    await p.waitForFunction(() => window.__fl.after === 'hard_reset' && window.__fl.writeOpts, null, {timeout: 30000});
    const w = await p.evaluate(() => window.__fl.writeOpts);
    ok(w && w.n === 1 && w.address === 0 && w.length === cfg_len() && w.eraseAll === true && w.md5 === cfg.factoryMd5
       && asked.some((x) => x.action === 'fw_factory' && x.chip === 'esp32' && x.board === 'esp32-wroom32'),
       'written at 0x0 (its bootloader at 0x1000 inside), erased first: ' + JSON.stringify(w && w.all));
    await p.waitForSelector('#zmodal .fl-gw, #zmodal .fl-said', {timeout: 30000}).catch(() => {});
    await shot('4-flashed');
    // ---- (5.90.2) your own image: an app image alone and another chip's image refused, a full one flashed at 0x0 ----
    const image = (o) => {
      const u = Buffer.alloc(o.size || 0x40000, 0xff);
      const at = o.bootAt === undefined ? 0x1000 : o.bootAt;
      if (!o.appOnly) { u[at] = 0xe9; u[at + 1] = 3; u[at + 12] = o.chipId || 0; u[at + 13] = 0; u[0x8000] = 0xaa; u[0x8001] = 0x50; }
      else { u[0] = 0xe9; u[1] = 6; }
      if (o.mark) u.write(o.mark, 0x30000, 'latin1');
      return u;
    };
    const pick = async (name, buf) => {
      await p.setInputFiles('#zmodal .fl-drop input[type=file]', {name, mimeType: 'application/octet-stream', buffer: buf});
      await p.waitForFunction((n) => { const o = window.FL && FL.own; return o && o.name === n && !o.reading; }, name);
    };
    await p.evaluate(() => { window.__fl.writeOpts = null; window.__fl.after = null; window.__fl.baud = 0; });
    await again({chip: 'ESP32', flash: '4MB', vid: 0x303a}, '#zmodal .fl-board');
    ok(await p.evaluate(() => window.__fl.baud) === 921600, 'a native USB port keeps 921600 baud');
    await p.click('#zmodal .fl-choice[data-target="own"]');
    await p.waitForSelector('#zmodal .fl-drop');
    const o0 = await p.evaluate(() => ({boards: document.querySelectorAll('#zmodal .fl-board').length, next: !document.querySelector('#zmodal-foot .btn.primary').disabled,
      drop: document.querySelector('#zmodal .fl-drop').textContent}));
    ok(o0.boards === 0 && !o0.next && /Drop the image here/.test(o0.drop) && /factory\.bin/.test(o0.drop), 'own image: a drop zone, no boards, Next off until a file: ' + JSON.stringify(o0));
    await shot('own-0-empty');
    await pick('ZigmonGateway.ino.bin', image({appOnly: true}));
    const o1 = await p.evaluate(() => ({bad: (document.querySelector('#zmodal .fl-unsup') || {}).textContent || '', next: !document.querySelector('#zmodal-foot .btn.primary').disabled}));
    ok(/app image only/.test(o1.bad) && /over the air/.test(o1.bad) && !o1.next, 'an app image alone refused, pointed to the update over the air: ' + JSON.stringify(o1));
    await pick('s3-factory.bin', image({bootAt: 0x1000, chipId: 9}));
    const o2 = await p.evaluate(() => ({bad: (document.querySelector('#zmodal .fl-unsup') || {}).textContent || '', next: !document.querySelector('#zmodal-foot .btn.primary').disabled}));
    ok(/Built for esp32s3, not for this esp32/.test(o2.bad) && !o2.next, 'another chip\'s image refused: ' + JSON.stringify(o2));
    await pick('big.bin', image({size: 4 * 1048576 + 4096}));
    ok(/bigger than this ESP/.test(await p.textContent('#zmodal .fl-unsup')), 'an image bigger than the flash refused');
    const mine = image({mark: 'ZGWFW1|1.12.1|esp32|1|124|esp32-wroom32|'});
    await pick('ZigmonGateway-1.12.1-esp32-esp32-wroom32-factory.bin', mine);
    const o3 = await p.evaluate(() => ({sum: (document.querySelector('#zmodal .fl-own .fl-sum') || {}).textContent || '', warn: (document.querySelector('#zmodal .fl-own-warn') || {}).textContent || '',
      next: !document.querySelector('#zmodal-foot .btn.primary').disabled, steps: document.querySelectorAll('#zmodal .fl-stepper li').length}));
    const sha = require('crypto').createHash('sha256').update(mine).digest('hex');
    ok(/ZIGMon Gateway 1\.12\.1 · esp32\/esp32-wroom32/.test(o3.sum) && o3.sum.indexOf(sha.slice(0, 32)) >= 0 && /Not signed by ZIGMon/.test(o3.warn) && !o3.next,
       'a full image: what it is, its SHA-256, not signed - Next waits for the trust switch: ' + JSON.stringify(o3));
    await p.click('#zmodal .fl-own .fl-opt');
    await p.waitForFunction(() => !document.querySelector('#zmodal-foot .btn.primary').disabled);
    await shot('own-1-picked');
    await p.click('#zmodal-foot .btn.primary');
    await p.waitForSelector('#zmodal .fl-choice[data-backup]');
    ok(await p.evaluate(() => !document.querySelector('#zmodal .fl-choice[data-backup="update"]')), 'an own image: no update in place offered');
    await p.click('#zmodal-foot .btn.primary');
    await p.waitForSelector('#fl-go');
    const o4 = await p.textContent('#zmodal .fl-sum');
    ok(/your own file/.test(o4) && /ZIGMon Gateway 1\.12\.1/.test(o4), 'ready: your file named, not signed: ' + o4);
    await shot('own-2-ready');
    const nAsked = asked.length;
    await p.click('#fl-go');
    await p.waitForFunction(() => window.__fl.after === 'hard_reset' && window.__fl.writeOpts, null, {timeout: 30000});
    const wo = await p.evaluate(() => window.__fl.writeOpts);
    const md5 = require('crypto').createHash('md5').update(mine).digest('hex');
    ok(wo && wo.n === 1 && wo.address === 0 && wo.length === mine.length && wo.md5 === md5 && !asked.slice(nAsked).some((x) => x.action === 'fw_factory'),
       'your bytes written at 0x0, nothing fetched from ZIGMon: ' + JSON.stringify(wo && wo.all));
    await p.waitForFunction(() => FL.step >= 5, null, {timeout: 30000});
    ok(await p.evaluate(() => /Set up/.test((document.querySelector('#zmodal .fl-stepper li.now') || {}).textContent || '')), 'a ZIGMon gateway image: on to the set-up');
    // another firmware (no marker): ends at Done
    await p.evaluate(() => { window.__fl.writeOpts = null; window.__fl.after = null; });
    await again({chip: 'ESP32', flash: '4MB', vid: 0x10c4}, '#zmodal .fl-board');
    await p.click('#zmodal .fl-choice[data-target="own"]');
    await p.waitForSelector('#zmodal .fl-drop');
    await pick('other-firmware.bin', image({}));
    ok(/Another firmware/.test(await p.textContent('#zmodal .fl-own .fl-sum')), 'no marker: another firmware');
    await p.click('#zmodal .fl-own .fl-opt');
    await p.click('#zmodal-foot .btn.primary');
    await p.waitForSelector('#zmodal .fl-choice[data-backup]');
    await p.click('#zmodal-foot .btn.primary');
    await p.waitForSelector('#fl-go');
    await p.click('#fl-go');
    await p.waitForFunction(() => window.__fl.after === 'hard_reset', null, {timeout: 30000});
    await p.waitForFunction(() => /Your image is on it/.test((document.querySelector('#zmodal .fl-hero') || {}).textContent || ''), null, {timeout: 30000});
    ok(await p.evaluate(() => document.querySelectorAll('#zmodal .fl-stepper li').length) === 5, 'another firmware: five steps, ends at Done');
    await shot('own-3-done');
    // ---- an ESP32-S3 with 4 MB: still refused ----
    await again({chip: 'ESP32-S3', flash: '4MB', vid: 0x303a}, '#zmodal .fl-unsup');
    ok(/needs 16 MB/.test(await p.textContent('#zmodal .fl-unsup')), 'a 4 MB ESP32-S3 still refused');
    // ---- a WROOM-32 with the gateway on it: the updater in factory, the program in ota_0 ----
    const crc = (u8) => { let c = 0; for (const x of u8) { c ^= x; for (let k = 0; k < 8; k++) c = (c >>> 1) ^ (0xEDB88320 & -(c & 1)); } return (~c) >>> 0; };
    const le = (n) => [n & 255, (n >>> 8) & 255, (n >>> 16) & 255, n >>> 24];
    const otaOf = (seq) => { const e = new Array(32).fill(0xff); le(seq).forEach((x, i) => { e[i] = x; }); le(crc(le(seq))).forEach((x, i) => { e[28 + i] = x; }); return e; };
    const disk = {table: cfg.table, ota: otaOf(1), appAt: 0x110000, mark: 'ZGWFW1|1.11.9|esp32|1|123|esp32-wroom32|'};
    await p.evaluate(() => { window.__fl.writeOpts = null; window.__fl.after = null; });
    await again({chip: 'ESP32', flash: '4MB', vid: 0x10c4, disk}, '#zmodal .fl-onit');
    const on = await p.evaluate(() => ({on: document.querySelector('#zmodal .fl-onit').textContent, board: (document.querySelector('#zmodal .fl-board.on') || {}).dataset}));
    ok(/ZIGMon Gateway 1\.11\.9 is on it/.test(on.on) && /ota_0/.test(on.on) && /1\.12\.0 can replace it/.test(on.on), 'found on it: ' + JSON.stringify(on));
    await p.click('#zmodal-foot .btn.primary');
    await p.waitForSelector('#zmodal .fl-choice[data-backup="update"]');
    const up = await p.evaluate(() => ({on: document.querySelector('#zmodal .fl-choice.on').dataset.backup, words: document.querySelector('#zmodal .fl-choice[data-backup="update"]').textContent}));
    ok(up.on === 'update' && /its program slot \(ota_0, beside the updater\)/.test(up.words), 'update offered, into ota_0: ' + JSON.stringify(up));
    await p.click('#zmodal-foot .btn.primary');
    await p.waitForSelector('#fl-go');
    await p.click('#fl-go');
    await p.waitForFunction(() => window.__fl.after === 'hard_reset' && window.__fl.writeOpts, null, {timeout: 30000});
    const wu = await p.evaluate(() => window.__fl.writeOpts);
    ok(wu && wu.eraseAll === false && wu.n === 2 && wu.all[0][0] === 0x110000 && wu.all[0][2] === 0xe9 && wu.all[1][0] === 0xf000 && wu.all[1][1] === 0x1000,
       'the program into ota_0, the otadata beside the entry booting now, settings kept: ' + JSON.stringify(wu && wu.all));
    await shot('update');
    ok(!errors.length, 'page errors: ' + errors.join(' | '));
  } catch (e) {
    out.bad.push('the script: ' + String(e && e.stack || e).slice(0, 600));
    await shot('failed');
  }
  await b.close();
  console.log(JSON.stringify(out));
})();
function cfg_len() { return cfg.factorySize; }
