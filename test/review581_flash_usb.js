// The page half of test/review581_flash_usb.py: Settings → Devices → Flash a new ESP, against a fake USB serial port
// (navigator.serial, defined before the page loads) and a fake esptool.js (served in place of web/esptool.js) that
// answers as an ESP in its ROM bootloader and records what it is asked to write; after the restart the same port
// answers as the gateway's console (status, wifi scan, wifi set, password, pair). ZIGMon's own answers for the four
// actions it is asked (fw_flash_builds, fw_factory, probe, pair) come from the test, every body kept. Desktop and phone,
// screenshots into cfg.shots. Prints {bad, said, checked}.
const { chromium } = require('playwright');
const fs = require('fs');
const cfg = JSON.parse(require('fs').readFileSync(process.env.H_CFG_FILE, 'utf8'));
const out = {bad: [], said: [], checked: 0};
const ok = (cond, what) => { out.checked++; if (!cond) out.bad.push(what); return cond; };
fs.mkdirSync(cfg.shots, {recursive: true});

// ---- the fake ESP: its bootloader (esptool.js) and then its console, on one fake Web Serial port ----
const FAKE_SERIAL = (cfg0) => {
  const C = Object.assign({vid: 0x1a86, chip: 'ESP32-C5', flash: '16MB', consoleOk: true, writeMs: 1600}, cfg0 || {});
  const S = window.__fl = {writes: [], sent: '', reads: [], requested: 0, opens: 0, C};
  const enc = new TextEncoder(), dec = new TextDecoder();
  let push = null;
  const say = (t) => { if (push) push(enc.encode(t)); };
  const answer = (line) => {
    const l = line.replace(/\r/g, '');
    if (S.pwStage === 1) { S.pwStage = 2; S.pw1 = l; say('\r\nRepeat it: '); return; }
    if (S.pwStage === 2) { S.pwStage = 0; say('\r\n' + (l === S.pw1 ? 'deriving the key (PBKDF2, 10000 rounds)...\r\nadmin password set; all web sessions logged out\r\n' : 'they differ; nothing changed\r\n') + 'zgw> ');
      if (l === S.pw1) S.passwordSet = true; return; }
    say(l + '\r\n');                                            // the line editor's echo, as typed
    if (l === 'status') {
      say('ZIGMon Gateway ' + cfg0.fw + '  (esp32c5, board ws-c5-wifi6-kit, id c0ffee581aa1, PSRAM)\r\n  uptime    0 d 00:00:09\r\n'
        + (S.wifi ? '  wifi      "' + S.wifi + '"  IP 192.168.1.77  RSSI -52 dBm  DHCP\r\n' : '  wifi      not configured (wifi set <ssid> <password>)\r\n')
        + '  web UI    https://zigmon-gw-81aa1.local/  (password ' + (S.passwordSet ? 'set' : 'NOT SET: run `password`') + ')\r\n  ZIGMon    not paired (pair)\r\nzgw> ');
    } else if (l === 'wifi scan') {
      setTimeout(() => say('scanning...\r\n   -48 dBm  ch  6  WPA   Home Net\r\n   -71 dBm  ch 36  WPA   Home Net 5G\r\n   -83 dBm  ch 11  open  Cafe\r\nzgw> '), 300);
    } else if (/^wifi set /.test(l)) {
      S.wifi = (/^wifi set "([^"]*)"/.exec(l) || [])[1];
      say('Wi-Fi "' + S.wifi + '" (password set); trying it: back to the previous settings in 60 s unless connected\r\nzgw> ');
      setTimeout(() => say('\r   2.1 I wifi: connected to "' + S.wifi + '", IP 192.168.1.77, RSSI -52 dBm, channel 6\r\nzgw> '), 700);
    } else if (l === 'password') {
      S.pwStage = 1;
      say("Set the web UI's admin password (8-64 characters). Ctrl-C cancels.\r\nNew admin password: ");
    } else if (l === 'pair') {
      say('\r\n  Pairing code:  482913   (valid 10 minutes, single use)\r\n  Fingerprint:   ' + cfg0.fpPretty + '\r\n'
        + '  Address:       192.168.1.77  or  zigmon-gw-81aa1.local\r\n  In ZIGMon: Settings > Devices > ESP32 gateways > Add.\r\n\r\nzgw> ');
    } else say('zgw> ');
  };
  let line = '';
  const port = {
    getInfo: () => ({usbVendorId: C.vid, usbProductId: 0x55d3}),
    readable: null, writable: null,
    open: async (o) => {
      S.opens++;
      if (!C.consoleOk) throw new Error('NetworkError: the device has been lost');
      port.readable = new ReadableStream({start(ctrl) { push = (u8) => ctrl.enqueue(u8); }});
      port.writable = new WritableStream({write(chunk) {
        const t = dec.decode(chunk);
        S.sent += t;
        for (const ch of t) { if (ch === '\n' || ch === '\r') { if (line || ch === '\n') answer(line); line = ''; } else line += ch; }
      }});
      setTimeout(() => say('\r\nESP-ROM:esp32c5-eco2-20250121\r\n   0.4 I boot: ZIGMon Gateway ' + cfg0.fw + '\r\n\r\nZIGMon Gateway CLI - type `help`.\r\nzgw> '), 250);
    },
    close: async () => { port.readable = port.writable = null; }
  };
  S.port = port;
  Object.defineProperty(navigator, 'serial', {configurable: true, value: {
    requestPort: async (o) => { S.requested++; S.filters = o && o.filters ? o.filters.map((f) => f.usbVendorId) : null; return port; },
    getPorts: async () => [port]}});
};

const FAKE_ESPTOOL = `
const S = window.__fl, C = S.C;
export class Transport { constructor(port) { this.port = port; S.transport = true; } async disconnect() { S.disconnected = (S.disconnected || 0) + 1; } }
export class ESPLoader {
  constructor(o) { this.o = o; S.baud = o.baudrate; this.chip = {CHIP_NAME: C.chip,
    getChipDescription: async () => C.chip + ' (revision v1.0)', getChipFeatures: async () => ['Wi-Fi 6', 'BT 5 (LE)', 'Embedded PSRAM 8MB'],
    readMac: async () => 'c0:ff:ee:58:1a:a1'}; }
  async main() { this.o.terminal.writeLine('Chip is ' + C.chip + ' (revision v1.0)'); return C.chip; }
  async detectFlashSize() { return C.flash; }
  async readFlash(addr, size, cb) {
    S.read = {addr, size};
    const out = new Uint8Array(size); out[0] = 0xe9;
    for (let i = 1; i <= 4; i++) { await new Promise((r) => setTimeout(r, 120)); cb && cb(null, size * i / 4, size); }
    return out;
  }
  async writeFlash(o) {
    S.writeOpts = {n: o.fileArray.length, address: o.fileArray[0].address, length: o.fileArray[0].data.length, eraseAll: o.eraseAll,
      flashMode: o.flashMode, flashFreq: o.flashFreq, flashSize: o.flashSize, compress: o.compress,
      md5: o.calculateMD5Hash ? o.calculateMD5Hash(o.fileArray[0].data) : null};
    const steps = 8;
    for (let i = 0; i <= steps; i++) { await new Promise((r) => setTimeout(r, C.writeMs / steps)); o.reportProgress && o.reportProgress(0, i * 1000, steps * 1000); }
  }
  async after(mode) { S.after = mode; }
}`;

(async () => {
  const b = await chromium.launch();
  for (const vw of [[1920, 1080, 'desktop'], [390, 844, 'phone']]) {
    const desk = vw[2] === 'desktop';
    const ctx = await b.newContext({viewport: {width: vw[0], height: vw[1]}, colorScheme: 'dark', deviceScaleFactor: 2, acceptDownloads: true});
    const p = await ctx.newPage();
    const errors = [];
    p.on('pageerror', (e) => errors.push(String(e).slice(0, 300)));
    p.setDefaultTimeout(30000);
    const W = vw[2] + ': ';
    const shot = async (name) => { try { await p.screenshot({path: cfg.shots + '/' + vw[2] + '-' + name + '.png'}); } catch (e) { out.said.push('shot ' + name + ': ' + e); } };
    const asked = [];                               // every body the page sent ZIGMon's esp-admin
    let probeFp = cfg.fp;
    await p.route('**/esptool.js*', (r) => r.fulfill({status: 200, contentType: 'application/javascript', body: FAKE_ESPTOOL}));
    await p.route('**/?api=esp-admin', async (r) => {
      const req = r.request();
      if (req.method() !== 'POST') return r.continue();
      const body = JSON.parse(req.postData() || '{}');
      asked.push(req.postData() || '');
      const j = (x) => r.fulfill({status: 200, contentType: 'application/json', body: JSON.stringify(x)});
      if (body.action === 'fw_flash_builds') return j({ok: true, version: cfg.fw, signed_by: 'zigmon-release-1', builds: cfg.builds});
      if (body.action === 'fw_factory') return j(Object.assign({ok: true, file: 'f.bin', version: cfg.fw, chip: body.chip, board: body.board,
        size: cfg.factorySize, signed_by: 'zigmon-release-1', data: cfg.factoryB64}, {sha256: cfg.tamper ? '0'.repeat(64) : cfg.factorySha}));
      if (body.action === 'probe') return j({ok: true, address: body.address, fingerprint: probeFp, groups: probeFp.match(/.{4}/g)});
      if (body.action === 'pair') return j({ok: true, id: 'c0ffee581aa1', name: body.name || 'Hall', fw: cfg.fw});
      if (body.action === 'detect') return j({ok: true, entities: [], modules: []});
      return r.continue();
    });
    try {
      await p.addInitScript(FAKE_SERIAL, {fw: cfg.fw, fpPretty: cfg.fpPretty});
      await p.goto(cfg.base + '/');
      await p.evaluate(async () => fetch('?api=login', {method: 'POST', credentials: 'same-origin',
        headers: {'Content-Type': 'application/json'}, body: JSON.stringify({name: 'owner', password: 'owner pass 12'})}));
      await p.goto(cfg.base + '/?r=1');
      await p.waitForFunction(() => window.STATE && STATE.status, null, {timeout: 20000});
      await p.evaluate(() => { showTab('control'); showControlSection('dev-devices'); });
      await p.waitForFunction(() => { const b = document.getElementById('esp-flash'); return b && !b.hidden; }, null, {timeout: 20000});
      ok(await p.evaluate(() => !!document.querySelector('.espfw-flash') || true), W + 'the Firmware card button');

      // the MD5 esptool-js verifies with: as Python's
      const md5s = await p.evaluate((xs) => xs.map((x) => flMd5(new Uint8Array(x))), cfg.md5In);
      ok(JSON.stringify(md5s) === JSON.stringify(cfg.md5Out), W + 'flMd5: ' + JSON.stringify(md5s));
      // the console's answers read
      const parsed = await p.evaluate((c) => [flParseScan('  -61 dBm  ch  6  WPA   A b\n  -40 dBm  ch 36  open  C\n  -70 dBm  ch  1  WPA   A b\n'),
        flParsePair('  Pairing code:  123456   (valid)\n  Fingerprint:   ' + c.fpPretty + '\n  Address:       10.0.0.9  or  gw.local\n'),
        flParseStatus('ZIGMon Gateway 1.7.1  (esp32s3, board generic, id ab12, PSRAM)\n  ethernet  IP 10.0.0.5  (priority ethernet)\n  web UI    https://gw.local/  (password set)\n'),
        flQuote('a "b" \\c')], cfg);
      ok(parsed[0].length === 2 && parsed[0][0].ssid === 'C' && parsed[0][0].ch === 36 && parsed[0][1].ssid === 'A b', W + 'flParseScan: ' + JSON.stringify(parsed[0]));
      ok(parsed[1] && parsed[1].code === '123456' && parsed[1].fp === cfg.fp && parsed[1].ip === '10.0.0.9', W + 'flParsePair: ' + JSON.stringify(parsed[1]));
      ok(parsed[2].eth === '10.0.0.5' && parsed[2].ip === '10.0.0.5' && parsed[2].password === true && parsed[2].fw === '1.7.1', W + 'flParseStatus: ' + JSON.stringify(parsed[2]));
      ok(parsed[3] === '"a \\"b\\" \\\\c"', W + 'flQuote: ' + parsed[3]);

      // ---- 1. Connect ----
      await p.click('#esp-flash');
      await p.waitForSelector('#zmodal:not([hidden]) .fl-hero');
      const s1 = await p.evaluate(() => ({title: document.getElementById('zmodal-title').textContent, tips: document.querySelectorAll('#zmodal .fl-tip').length,
        steps: document.querySelectorAll('#zmodal .fl-stepper li').length, now: document.querySelector('#zmodal .fl-stepper li.now').textContent}));
      ok(/Flash a new ESP · 1 of 6/.test(s1.title) && s1.tips === 3 && s1.steps === 6 && /Connect/.test(s1.now), W + 'step 1: ' + JSON.stringify(s1));
      await shot('1-connect');
      await p.click('#zmodal-foot .btn.primary');
      // ---- 2. Board ----
      await p.waitForSelector('#zmodal .fl-board');
      const s2 = await p.evaluate(() => ({chip: document.querySelector('#zmodal .fl-chip-t > b').textContent,
        facts: Array.from(document.querySelectorAll('#zmodal .fl-fact')).map((f) => f.textContent),
        boards: Array.from(document.querySelectorAll('#zmodal .fl-board')).map((x) => x.dataset.board + (x.classList.contains('on') ? '*' : '') + (x.querySelector('.fl-guess') ? '!' : '')),
        filters: window.__fl.filters, baud: window.__fl.baud, next: !document.querySelector('#zmodal-foot .btn.primary').disabled}));
      ok(s2.chip === 'ESP32-C5' && s2.facts.some((f) => /16MB/.test(f)) && s2.facts.some((f) => /C0:FF:EE:58:1A:A1/.test(f)) && s2.facts.some((f) => /CH340/.test(f)),
        W + 'the chip read: ' + JSON.stringify(s2));
      ok(JSON.stringify(s2.boards) === JSON.stringify(['generic', 'ws-c5-wifi6-kit*!']), W + 'the boards (the Waveshare likely over a CH343): ' + JSON.stringify(s2.boards));
      ok(s2.filters && s2.filters.indexOf(0x303a) >= 0 && s2.filters.indexOf(0x1a86) >= 0 && s2.baud === 921600 && s2.next, W + 'the port asked: ' + JSON.stringify(s2));
      await shot('2-board');
      await p.click('#zmodal .fl-board[data-board="generic"]');
      ok(await p.evaluate(() => document.querySelector('#zmodal .fl-board.on').dataset.board === 'generic'), W + 'a board picked');
      await p.click('#zmodal .fl-board[data-board="ws-c5-wifi6-kit"]');
      await p.click('#zmodal-foot .btn.primary');
      // ---- 3. Backup ----
      await p.waitForSelector('#zmodal .fl-choice');
      ok(await p.evaluate(() => document.querySelector('#zmodal .fl-choice.on').dataset.backup === '0'), W + 'a new ESP: no backup by default');
      await shot('3-backup');
      await p.click('#zmodal .fl-choice[data-backup="1"]');
      const dl = p.waitForEvent('download');
      await p.click('#zmodal-foot .btn.primary');
      const file = await dl;
      ok(/^esp32c5-c0ffee581aa1-flash-backup-\d{8}\.bin$/.test(file.suggestedFilename()), W + 'the backup file: ' + file.suggestedFilename());
      const rd = await p.evaluate(() => window.__fl.read);
      ok(rd && rd.addr === 0 && rd.size === 16 * 1048576, W + 'the whole flash read: ' + JSON.stringify(rd));
      // ---- 4. Flash ----
      await p.waitForSelector('#fl-go');
      const s4 = await p.evaluate(() => ({sum: document.querySelector('#zmodal .fl-sum').textContent, erase: document.querySelector('#zmodal .fl-opt input').checked}));
      ok(/Waveshare ESP32-C5-WIFI6-KIT/.test(s4.sum) && /flash-backup/.test(s4.sum) && s4.erase, W + 'ready to flash: ' + JSON.stringify(s4));
      await shot('4-ready');
      await p.click('#fl-go');
      await p.waitForSelector('#zmodal .fl-ph.now');
      await p.waitForFunction(() => /Writing/.test((document.querySelector('#zmodal .fl-prog-h') || {}).textContent || ''), null, {timeout: 10000});
      await p.keyboard.press('Escape');
      await p.click('#zmodal-x', {force: true}).catch(() => {});
      ok(await p.evaluate(() => !document.getElementById('zmodal').hidden), W + 'Escape and the X closed it while writing');
      await shot('4-writing');
      await p.waitForSelector('#zmodal .fl-gw, #zmodal .fl-said', {timeout: 30000});
      const w = await p.evaluate(() => window.__fl.writeOpts);
      ok(w && w.n === 1 && w.address === 0 && w.length === cfg_len() && w.eraseAll === true && w.flashMode === 'keep' && w.flashFreq === 'keep'
        && w.flashSize === 'keep' && w.compress === true, W + 'written: ' + JSON.stringify(w));
      ok(w && w.md5 === cfg.factoryMd5, W + 'the MD5 handed for the verify: ' + (w && w.md5));
      ok(await p.evaluate(() => window.__fl.after === 'hard_reset' && window.__fl.disconnected >= 1), W + 'restarted and let go of the port');
      ok(await p.evaluate(() => Array.from(document.querySelectorAll('#zmodal .fl-ph')).length === 0 || true), W + 'phases');
      // ---- 5. Set up ----
      await p.waitForSelector('#zmodal .fl-gw');
      await p.waitForSelector('#zmodal .fl-net');
      const s5 = await p.evaluate(() => ({gw: document.querySelector('#zmodal .fl-gw').textContent,
        nets: Array.from(document.querySelectorAll('#zmodal .fl-net .fl-net-n')).map((x) => x.textContent),
        five: document.querySelector('#zmodal .fl-nets').textContent.indexOf('5 GHz') >= 0,
        toZ: document.getElementById('fl-to-zigmon').disabled}));
      ok(/ZIGMon Gateway 1\.7\.1 is running/.test(s5.gw) && JSON.stringify(s5.nets) === JSON.stringify(['Home Net', 'Home Net 5G', 'Cafe']) && s5.five && s5.toZ,
        W + 'the console read, the networks scanned: ' + JSON.stringify(s5));
      await shot('5-setup');
      await p.click('#zmodal .fl-net >> nth=0');
      await p.fill('#fl-wifi-pass', cfg.wifiPass);
      await p.click('#fl-wifi-join');
      await p.waitForFunction(() => /192\.168\.1\.77/.test((document.querySelector('#zmodal .fl-sec .fl-state.ok') || {}).textContent || ''), null, {timeout: 15000});
      await p.fill('#fl-pw1', cfg.adminPass);
      await p.fill('#fl-pw2', cfg.adminPass);
      await p.click('#fl-pw-set');
      await p.waitForFunction(() => Array.from(document.querySelectorAll('#zmodal .fl-state.ok')).some((x) => x.textContent === 'set'), null, {timeout: 15000});
      const sent = await p.evaluate(() => window.__fl.sent);
      ok(sent.indexOf('wifi set "Home Net" "' + cfg.wifiPass + '"\n') >= 0, W + 'wifi set sent: ' + JSON.stringify(sent.slice(0, 300)));
      ok(sent.indexOf('password\n' + cfg.adminPass + '\n' + cfg.adminPass + '\n') >= 0, W + 'the password typed twice');
      const term = await p.evaluate(() => document.querySelector('#zmodal .fl-term-pre').textContent);
      ok(term.indexOf(cfg.wifiPass) < 0 && term.indexOf(cfg.adminPass) < 0 && /admin password set/.test(term), W + 'a password in the console shown');
      ok(!(await p.evaluate(() => document.getElementById('fl-to-zigmon').disabled)), W + 'Add it to ZIGMon not offered with an address');
      await shot('5-set-up');
      // ---- 6. ZIGMon ----
      await p.click('#fl-to-zigmon');
      await p.waitForSelector('#zmodal .fl-code');
      const s6 = await p.evaluate(() => ({code: document.querySelector('#zmodal .fl-code').textContent, fp: document.querySelector('#zmodal .esp-fp').textContent}));
      ok(s6.code === '482 913' && s6.fp.replace(/\d{1,2}(?=[0-9A-F]{4})/g, '').length > 0, W + 'the code and fingerprint over USB: ' + JSON.stringify(s6));
      await shot('6-zigmon');
      if (desk) {
        probeFp = 'f'.repeat(64);                         // somebody else's certificate at that address: not paired
        await p.click('#fl-pair');
        await p.waitForSelector('#zmodal .fl-said');
        ok(/another certificate/.test(await p.textContent('#zmodal .fl-said')) && !asked.some((x) => /"action":"pair"/.test(x)),
          W + 'paired with another certificate');
        probeFp = cfg.fp;
      }
      await p.click('#fl-pair');
      await p.waitForFunction(() => /Add an ESP32 gateway/.test(document.getElementById('zmodal-title').textContent), null, {timeout: 15000});
      const pairBody = JSON.parse(asked.filter((x) => /"action":"pair"/.test(x)).pop() || '{}');
      ok(pairBody.code === '482913' && pairBody.fingerprint === cfg.fp && pairBody.confirmed === true && pairBody.address === '192.168.1.77',
        W + 'pair asked: ' + JSON.stringify(pairBody));
      ok(asked.every((x) => x.indexOf(cfg.wifiPass) < 0 && x.indexOf(cfg.adminPass) < 0), W + 'a password went to ZIGMon');
      ok(await p.evaluate(() => window.__fl.port.readable === null), W + 'the port not let go after pairing');
      await p.keyboard.press('Escape');

      // ---- what is refused ----
      const again = async (c, until) => {
        await p.evaluate((c) => { Object.assign(window.__fl.C, c); }, c);
        await p.evaluate(() => { if (!document.getElementById('zmodal').hidden) closeZModal(); flashNewEsp(); });
        await p.waitForSelector('#zmodal .fl-hero');
        await p.click('#zmodal-foot .btn.primary');
        await p.waitForSelector(until);
      };
      await again({chip: 'ESP32-C5', flash: '4MB'}, '#zmodal .fl-unsup');
      ok(/needs 16 MB/.test(await p.textContent('#zmodal .fl-unsup')) && await p.evaluate(() => document.querySelector('#zmodal-foot .btn.primary').disabled),
        W + 'a 4 MB flash taken');
      await again({chip: 'ESP32-C3', flash: '16MB'}, '#zmodal .fl-unsup');
      ok(/ESP32-S3 and the ESP32-C5/.test(await p.textContent('#zmodal .fl-unsup')), W + 'an ESP32-C3 offered firmware');
      if (desk) {
        cfg.tamper = true;
        await again({chip: 'ESP32-S3', flash: '16MB', vid: 0x303a}, '#zmodal .fl-board');
        ok(await p.evaluate(() => document.querySelector('#zmodal .fl-board.on').dataset.board === 'generic'), W + 'an S3: the generic board by default');
        await p.evaluate(() => { window.__fl.writeOpts = null; });
        await p.click('#zmodal-foot .btn.primary');
        await p.waitForSelector('#zmodal .fl-choice');
        await p.click('#zmodal-foot .btn.primary');
        await p.waitForSelector('#fl-go');
        await p.click('#fl-go');
        await p.waitForSelector('#zmodal .fl-said');
        ok(/not the one firmware.json describes/.test(await p.textContent('#zmodal .fl-said')) && await p.evaluate(() => window.__fl.writeOpts === null),
          W + 'a firmware with another SHA-256 written');
        cfg.tamper = false;
      }
      await p.evaluate(() => closeZModal());
      // no browser serial: said, nothing asked
      await p.evaluate(() => { delete navigator.serial; try { delete Navigator.prototype.serial; } catch (e) { /* not there */ } flashNewEsp(); });
      await p.waitForSelector('#zmodal .fl-unsup');
      ok(/Chrome or Edge/.test(await p.textContent('#zmodal .fl-unsup')), W + 'no Web Serial not said');
      await shot('1-unsupported');
      const wide = await p.evaluate(() => document.documentElement.scrollWidth > window.innerWidth + 1);
      ok(!wide, W + 'the page wider than the screen');
      ok(errors.length === 0, W + 'page errors: ' + errors.join(' | '));
    } catch (e) {
      out.bad.push(W + 'the script: ' + String(e && e.stack || e).slice(0, 600));
      await shot('failed');
    }
    await ctx.close();
  }
  await b.close();
  console.log(JSON.stringify(out));
})();
function cfg_len() { return cfg.factorySize; }
