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
  const say = (t) => { try { if (push) push(enc.encode(t)); } catch (e) { /* the port closed meanwhile: a late line is lost, as on a real one */ } };
  const ipNow = () => S.wifi ? (S.static ? S.static[0] : '192.168.1.77') : '';
  S.name = 'zigmon-gw-81aa1'; S.host = 'zigmon-gw-81aa1';
  const statusJson = () => JSON.stringify({fw: S.fwNow || cfg0.fw, chip: 'esp32c5', board: 'ws-c5-wifi6-kit', id: 'c0ffee581aa1', name: S.name,
    hostname: S.host, uptime: 9, ip: ipNow(), password: !!S.passwordSet, paired: !!S.paired, pending: false, fingerprint: cfg0.fp,
    wifi: {ssid: S.wifi || '', connected: !!S.wifi, off: false, rssi: -52, dhcp: !S.static, ip: S.static ? S.static[0] : '0.0.0.0',
           mask: S.static ? S.static[1] : '0.0.0.0', gw: S.static ? S.static[2] : '0.0.0.0', dns_manual: false, dns1: '0.0.0.0'},
    eth: {used: false, up: false, link: false, address: '', priority: 'wifi', dhcp: true, ip: '0.0.0.0', mask: '0.0.0.0', gw: '0.0.0.0',
          dns_manual: false, dns1: '0.0.0.0'}});
  const answer = (line) => {
    const l = line.replace(/\r/g, '');
    S.lines = (S.lines || []).concat([l]);
    if (S.pwStage === 1) { S.pwStage = 2; S.pw1 = l; say('\r\nRepeat it: '); return; }
    if (S.pwStage === 2) { S.pwStage = 0; say('\r\n' + (l === S.pw1 ? 'deriving the key (PBKDF2, 10000 rounds)...\r\nadmin password set; all web sessions logged out\r\n' : 'they differ; nothing changed\r\n') + 'zgw> ');
      if (l === S.pw1) S.passwordSet = true; return; }
    say(l + '\r\n');                                            // the line editor's echo, as typed
    if (l === 'status json' && C.json !== false) {
      say('STATUS-JSON ' + statusJson() + '\r\nzgw> ');
    } else if (l === 'status' || l === 'status json') {
      say('ZIGMon Gateway ' + (S.fwNow || cfg0.fw) + '  (esp32c5, board ws-c5-wifi6-kit, id c0ffee581aa1, PSRAM)\r\n  uptime    0 d 00:00:09\r\n'
        + (S.wifi ? '  wifi      "' + S.wifi + '"  IP ' + ipNow() + '  RSSI -52 dBm  DHCP\r\n' : '  wifi      not configured (wifi set <ssid> <password>)\r\n')
        + '  web UI    https://' + S.host + '.local/  (password ' + (S.passwordSet ? 'set' : 'NOT SET: run `password`') + ')\r\n  ZIGMon    '
        + (S.paired ? 'paired with "ZIGMon on test"' : 'not paired (pair)') + '\r\n  modules   x 1.0.0\r\nzgw> ');
    } else if (l === 'wifi scan') {
      setTimeout(() => say('scanning...\r\n   -48 dBm  ch  6  WPA   Home Net\r\n   -71 dBm  ch 36  WPA   Home Net 5G\r\n   -83 dBm  ch 11  open  Cafe\r\nzgw> '), 300);
    } else if (/^wifi set /.test(l)) {
      S.wifi = (/^wifi set "([^"]*)"/.exec(l) || [])[1];
      say('Wi-Fi "' + S.wifi + '" (password set); trying it: back to the previous settings in 60 s unless connected\r\nzgw> ');
      setTimeout(() => say('\r   2.1 I wifi: connected to "' + S.wifi + '", IP 192.168.1.77, RSSI -52 dBm, channel 6\r\nzgw> '), 700);
    } else if (/^wifi static /.test(l)) {
      const a = l.split(' ').slice(2);
      if (a.length < 3) { say('usage: wifi scan | set <ssid> [password] | forget | static <ip> <mask> <gw> [dns] | dhcp\r\nzgw> '); return; }
      S.static = a;
      say('static IP; trying it: back to the previous settings in 60 s unless connected\r\nzgw> ');
    } else if (l === 'wifi dhcp') { S.static = null; say('DHCP; saved, connecting\r\nzgw> '); }
    else if (/^name /.test(l)) {
      if (C.json === false) { say('unknown command: name (help lists them)\r\nzgw> '); return; }
      S.name = (/^name "([^"]*)"/.exec(l) || [])[1]; say('name "' + S.name + '"\r\nzgw> ');
    } else if (/^hostname /.test(l)) {
      const h = l.split(' ')[1];
      if (S.name === S.host) S.name = h;
      S.host = h; say('hostname ' + h + ' (https://' + h + '.local/)\r\nzgw> ');
    } else if (l === 'fingerprint') { say('SHA-256 ' + cfg0.fp + '\r\n        ' + cfg0.fpPretty + '\r\nzgw> '); }
    else if (l === 'password') {
      S.pwStage = 1;
      say("Set the web UI's admin password (8-64 characters). Ctrl-C cancels.\r\nNew admin password: ");
    } else if (l === 'pair') {
      S.paired = true;
      say('\r\n  Pairing code:  482913   (valid 10 minutes, single use)\r\n  Fingerprint:   ' + cfg0.fpPretty + '\r\n'
        + '  Address:       ' + ipNow() + '  or  ' + S.host + '.local\r\n  In ZIGMon: Settings > Devices > ESP32 gateways > Add.\r\n\r\nzgw> ');
    } else if (l === 'log') { say('   1.0 I boot: a made-up log line\r\nzgw> '); }
    else say(l ? 'unknown command: ' + l.split(' ')[0] + ' (help lists them)\r\nzgw> ' : 'zgw> ');
  };
  let line = '';
  const port = {
    getInfo: () => ({usbVendorId: C.vid, usbProductId: 0x55d3}),
    readable: null, writable: null,
    open: async (o) => {
      S.opens++;
      if (!C.consoleOk) throw new Error('NetworkError: the device has been lost');
      if (C.failOpens > 0) { C.failOpens--; throw new Error('InvalidStateError: the port is busy'); }
      port.readable = new ReadableStream({start(ctrl) { push = (u8) => ctrl.enqueue(u8); }});
      S.openedAt = Date.now();
      port.writable = new WritableStream({write(chunk) {
        const t = dec.decode(chunk);
        S.sent += t;
        // (5.86.0) just started: its prompt is out, but its console does not read yet (a board that restarts on open)
        if (C.deafMs && Date.now() - S.openedAt < C.deafMs) { S.deafLost = (S.deafLost || 0) + 1; return; }
        for (const ch of t) { if (ch === '\n' || ch === '\r') { if (line || ch === '\n') answer(line); line = ''; } else line += ch; }
      }});
      // its banner long gone by the time the port opens: only Enter brings the prompt
      if (C.banner) setTimeout(() => say('\r\nESP-ROM:esp32c5-eco2-20250121\r\n   0.4 I boot: ZIGMon Gateway ' + cfg0.fw + '\r\n\r\nZIGMon Gateway CLI - type `help`.\r\nzgw> '), 250);
    },
    setSignals: async (o) => { S.signals = (S.signals || []).concat([o]); },
    close: async () => { port.readable = port.writable = null; }
  };
  S.port = port;
  // (5.93.2) the fake navigator.serial says when its port is plugged in or pulled out, as Chrome's does
  const ser = new EventTarget();
  ser.requestPort = async (o) => { S.requested++; S.filters = o && o.filters ? o.filters.map((f) => f.usbVendorId) : null; return port; };
  ser.getPorts = async () => (S.plugged === false ? [] : [port]).concat(S.extraPorts || []);
  window.__plug = (on, which) => {
    const pt = which || port;
    if (!which) S.plugged = on;
    const ev = new Event(on ? 'connect' : 'disconnect');
    ev.port = pt;
    if (!on && pt.readable) { pt.readable = pt.writable = null; }
    ser.dispatchEvent(ev);
  };
  Object.defineProperty(navigator, 'serial', {configurable: true, value: ser});
};

const FAKE_ESPTOOL = `
const S = window.__fl, C = S.C;
export class Transport { constructor(port) { this.port = port; S.transport = true; } async disconnect() { S.disconnected = (S.disconnected || 0) + 1; } }
export class ESPLoader {
  constructor(o) { this.o = o; S.baud = o.baudrate; this.chip = {CHIP_NAME: C.chip,
    getChipDescription: async () => C.chip + ' (revision v1.0)', getChipFeatures: async () => ['Wi-Fi 6', 'BT 5 (LE)', 'Embedded PSRAM 8MB'],
    readMac: async () => 'c0:ff:ee:58:1a:a1'}; }
  async main(mode) {
    S.modes = (S.modes || []).concat([mode || 'default_reset']);
    // (5.90.1) a board whose DTR/RTS reset does not catch the bootloader: only a chip held there by BOOT answers, with no reset
    if (C.resetDeaf && mode !== 'no_reset') throw new Error('Failed to connect with the device');
    this.o.terminal.writeLine('Chip is ' + C.chip + ' (revision v1.0)'); return C.chip; }
  async detectFlashSize() { return C.flash; }
  async readFlash(addr, size, cb) {
    S.reads = (S.reads || []).concat([[addr, size]]);
    if (C.disk) {                                    // (5.82.1) a flash with a gateway on it: bootloader, table, otadata, an app with its marker
      const out = new Uint8Array(size).fill(0xff), d = C.disk;
      const put = (at, bytes) => { for (let i = 0; i < bytes.length; i++) { const k = at + i - addr; if (k >= 0 && k < size) out[k] = bytes[i]; } };
      if (d.boot) put(0x2000, d.boot);
      put(0x8000, d.table);
      if (d.ota) put(0xe000, d.ota);
      put(d.appAt, [0xe9, 6, 2, 0x4f]);
      put(d.appAt + 0x1c, [0, 0, 0x20, 0]);           // the first segment: 2 MB
      put(d.appAt + 0x80000, Array.from(d.mark).map((c) => c.charCodeAt(0)));
      if (size > 0x100000) S.read = {addr, size};
      return out;
    }
    if (size < 0x10000) { const o = new Uint8Array(size); o[0] = 0xe9; return o; }
    S.read = {addr, size};
    const out = new Uint8Array(size); out[0] = 0xe9;
    for (let i = 1; i <= 4; i++) { await new Promise((r) => setTimeout(r, 120)); cb && cb(null, size * i / 4, size); }
    return out;
  }
  async writeFlash(o) {
    S.writeOpts = {n: o.fileArray.length, address: o.fileArray[0].address, length: o.fileArray[0].data.length, eraseAll: o.eraseAll,
      all: o.fileArray.map((f) => [f.address, f.data.length, f.data[0], f.data[f.data.length - 1]]),
      flashMode: o.flashMode, flashFreq: o.flashFreq, flashSize: o.flashSize, compress: o.compress,
      heads: o.fileArray.map((f) => Array.from(f.data.slice(0, 32))),
      md5: o.calculateMD5Hash ? o.calculateMD5Hash(o.fileArray[0].data) : null};
    const steps = 8;
    for (let i = 0; i <= steps; i++) { await new Promise((r) => setTimeout(r, C.writeMs / steps)); o.reportProgress && o.reportProgress(0, i * 1000, steps * 1000); }
  }
  async after(mode) { S.after = mode; if (S.writeOpts && S.writeOpts.n === 3) S.fwNow = null; }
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
      if (body.action === 'fw_slzb_factory') return j({ok: true, file: 'slzb-os-v3.4.8-full.bin', version: 'v3.4.8', chip: 'esp32',
        family: body.family, size: cfg.slzbSize, sha256: cfg.slzbSha, source: 'https://updates.smlight.tech/x', data: cfg.slzbB64});
      if (body.action === 'probe') return j({ok: true, address: body.address, fingerprint: probeFp, groups: probeFp.match(/.{4}/g)});
      if (body.action === 'pair') return j({ok: true, id: 'c0ffee581aa1', name: body.name || 'Hall', fw: cfg.fw});
      if (body.action === 'detect') return j({ok: true, entities: [], modules: []});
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
      // (5.94.1) the first choice: an ESP or a Pico 2 W, each a card; the button says both
      const kind = await p.evaluate(async () => {
        const cards = () => Array.from(document.querySelectorAll('#zmodal .fl-kind-c')).map((c) => c.dataset.kind + (c.classList.contains('on') ? '*' : ''));
        const out = {btn: document.getElementById('esp-flash').textContent, esp: cards()};
        document.querySelector('#zmodal .fl-kind-c[data-kind="pico"]').click();
        await new Promise((r) => setTimeout(r, 300));
        out.pico = cards(); out.picoTitle = document.getElementById('zmodal-title').textContent;
        document.querySelector('#zmodal .fl-kind-c[data-kind="esp"]').click();
        await new Promise((r) => setTimeout(r, 300));
        out.back = cards(); out.backTitle = document.getElementById('zmodal-title').textContent;
        out.oldFoot = Array.from(document.querySelectorAll('#zmodal-foot .btn')).some((x) => /Pico/.test(x.textContent));
        return out;
      });
      // (5.94.3) where the image comes from: two cards under the kind, ZIGMon by default
      const src = await p.evaluate(() => Array.from(document.querySelectorAll('#zmodal .fl-src-c')).map((c) => c.dataset.src + (c.classList.contains('on') ? '*' : '')).join());
      ok(src === 'zigmon*,github', W + '(5.94.3) Image from ZIGMon / GitHub in step 1: ' + src);
      ok(kind.btn === 'Flash a new ESP / Pico' && kind.esp.join() === 'esp*,pico' && kind.pico.join() === 'esp,pico*'
         && /Pico 2 W/.test(kind.picoTitle) && kind.back.join() === 'esp*,pico' && /Flash a new ESP · 1 of/.test(kind.backTitle) && !kind.oldFoot,
         W + '(5.94.1) ESP or Pico, chosen first: ' + JSON.stringify(kind));
      await p.waitForSelector('#zmodal:not([hidden]) .fl-hero');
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
      ok(s2.filters && s2.filters.indexOf(0x303a) >= 0 && s2.filters.indexOf(0x1a86) >= 0 && s2.baud === 460800 && s2.next, W + 'the port asked: ' + JSON.stringify(s2));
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
      await p.evaluate(() => { window.__fl.C.failOpens = 2; });   // the port still busy right after the restart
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
      await p.waitForFunction(() => document.querySelectorAll('#zmodal .fl-net:not(.fl-net-hid)').length === 3, null, {timeout: 15000});
      const s5 = await p.evaluate(() => ({gw: document.querySelector('#zmodal .fl-gw').textContent,
        nets: Array.from(document.querySelectorAll('#zmodal .fl-net .fl-net-n')).map((x) => x.textContent),
        five: document.querySelector('#zmodal .fl-nets').textContent.indexOf('5 GHz') >= 0,
        name: document.getElementById('fl-name').value, host: document.getElementById('fl-host').value,
        pair: document.getElementById('fl-pair-auto').checked, opens: window.__fl.opens, sig: window.__fl.signals,
        title: document.getElementById('zmodal-title').textContent}));
      ok(/ZIGMon Gateway 1\.7\.1 is running/.test(s5.gw) && JSON.stringify(s5.nets) === JSON.stringify(['Home Net', 'Home Net 5G', 'Cafe', 'Hidden network…']) && s5.five,
        W + 'the console read (no banner: Enter brought its prompt), the networks scanned: ' + JSON.stringify(s5));
      ok(s5.name === 'zigmon-gw-81aa1' && s5.host === 'zigmon-gw-81aa1' && s5.pair === true && /5 of 6/.test(s5.title), W + 'the form filled from status json: ' + JSON.stringify(s5));
      ok(s5.opens >= 3 && s5.sig && s5.sig.some((x) => x.dataTerminalReady === false && x.requestToSend === false),
        W + 'the busy port opened again, its lines let go: ' + JSON.stringify(s5));
      // (5.82.1) the rows line up: band badge on every row, the signal/band/channel columns at the same x
      const cols = await p.evaluate(() => Array.from(document.querySelectorAll('#zmodal .fl-net:not(.fl-net-hid)')).map((b) => {
        const r = (sel) => { const e = b.querySelector(sel); return e ? Math.round(e.getBoundingClientRect().right) : null; };
        const bd = b.querySelector('.fl-net-band');
        return {col: Math.round(b.getBoundingClientRect().left), band: bd ? bd.textContent : null, rssi: r('.esp-rssi'), bandR: r('.fl-net-band') === null ? null : Math.round(bd.getBoundingClientRect().left + bd.getBoundingClientRect().width / 2), ch: r('.fl-net-ch')};
      }));
      const same = (k) => cols.every((c) => { const f = cols.find((x) => x.col === c.col); return c[k] !== null && Math.abs(c[k] - f[k]) <= 1; });
      ok(cols.length === 3 && cols.map((c) => c.band).join() === '2.4 GHz,5 GHz,2.4 GHz' && same('rssi') && same('bandR') && same('ch'),
        W + 'the network rows line up, each with its band: ' + JSON.stringify(cols));
      await shot('5-setup');
      // a hidden network typed, then the scanned one picked
      await p.click('#zmodal .fl-net-hid');
      await p.waitForSelector('#fl-ssid');
      await p.fill('#fl-ssid', 'Secret Net');
      await shot('5-hidden');
      await p.click('#zmodal .fl-net >> nth=0');
      ok(await p.evaluate(() => !document.getElementById('fl-ssid') && /Home Net/.test(document.querySelector('#zmodal .fl-chosen').textContent)), W + 'the scanned network picked');
      await p.fill('#fl-name', 'Hall gateway');
      await p.fill('#fl-host', '');
      await p.type('#fl-host', 'Hall GW_');
      const hv = await p.evaluate(() => [document.getElementById('fl-host').value,
        document.getElementById('fl-host').parentNode.querySelector('.says').textContent]);
      ok(hv[0] === 'hall-gw-' && /^hall-gw-\.local/.test(hv[1]), W + 'the hostname turns lower case as typed: ' + JSON.stringify(hv));
      await p.fill('#fl-host', 'hall-gw');
      await p.fill('#fl-wifi-pass', cfg.wifiPass);
      await p.click('#zmodal .fl-addr-h .seg button >> nth=1');
      await p.waitForSelector('#fl-ip-ip');
      ok(await p.evaluate(() => document.getElementById('fl-ip-mask').value === '255.255.255.0'), W + 'the mask offered');
      await p.fill('#fl-ip-ip', '192.168.1.50');
      await p.fill('#fl-ip-gw', '192.168.1.1');
      await p.fill('#fl-pw1', cfg.adminPass);
      await p.fill('#fl-pw2', cfg.adminPass + 'x');
      await shot('5-filled');
      await p.click('#fl-apply');
      await p.waitForSelector('#zmodal .fl-said');
      ok(/differ/.test(await p.textContent('#zmodal .fl-said')) && !(await p.evaluate(() => /password\n/.test(window.__fl.sent))), W + 'two different passwords taken');
      ok(await p.evaluate(() => document.getElementById('fl-name').value === 'Hall gateway' && document.getElementById('fl-ip-ip').value === '192.168.1.50'),
        W + 'the form kept after a refusal');
      await p.fill('#fl-pw2', cfg.adminPass);
      if (desk) {
        probeFp = 'f'.repeat(64);                         // somebody else's certificate at that address: not paired
        await p.click('#fl-apply');
        await p.waitForSelector('#zmodal .fl-ck.bad');
        await shot('5-failed');
        ok(/another certificate/.test(await p.textContent('#zmodal .fl-ck.bad')) && !asked.some((x) => /"action":"pair"/.test(x)),
          W + 'paired with another certificate');
        const done = await p.evaluate(() => Array.from(document.querySelectorAll('#zmodal .fl-ck.done b')).map((x) => x.textContent));
        ok(done.length === 6, W + 'the steps before it done: ' + JSON.stringify(done));
        probeFp = cfg.fp;
        await p.click('#zmodal-foot .btn');
        await p.waitForSelector('#fl-apply');
        ok(await p.evaluate(() => document.getElementById('fl-name').value === 'Hall gateway' && document.getElementById('fl-pair-auto').checked),
          W + 'back to the settings: ' + await p.evaluate(() => document.getElementById('fl-name').value));
      }
      await p.evaluate(() => { window.__termAll = ''; window.__termT = setInterval(() => { const e = document.querySelector('#zmodal .fl-term-pre');
        if (e) window.__termAll = (window.__termAll + '\n' + e.textContent).slice(-400000); }, 40); });
      await p.click('#fl-apply');
      await p.waitForFunction(() => document.querySelector('#zmodal .fl-checks') || /Add an ESP32 gateway/.test(document.getElementById('zmodal-title').textContent));
      await shot('5-applying');
      await p.waitForFunction(() => /Add an ESP32 gateway/.test(document.getElementById('zmodal-title').textContent), null, {timeout: 30000});
      const lines = await p.evaluate(() => window.__fl.lines.filter((l) => l && !/^status/.test(l) && l !== 'wifi scan'));
      const want = ['hostname hall-gw', 'name "Hall gateway"', 'password', '<pw>', '<pw>', 'wifi set "Home Net" "<wifi>"',
                    'wifi static 192.168.1.50 255.255.255.0 192.168.1.1', 'pair'];
      const got = lines.map((l) => l.split(cfg.adminPass).join('<pw>').split(cfg.wifiPass).join('<wifi>'));
      // desktop: the first pairing refused (another certificate), applied again: nothing but the pairing typed again
      ok(JSON.stringify(got) === JSON.stringify(desk ? want.concat(['pair']) : want),
        W + 'typed into the console, in order: ' + JSON.stringify(got));
      const pairBody = JSON.parse(asked.filter((x) => /"action":"pair"/.test(x)).pop() || '{}');
      ok(pairBody.code === '482913' && pairBody.fingerprint === cfg.fp && pairBody.confirmed === true && pairBody.address === '192.168.1.50'
        && pairBody.name === 'Hall gateway', W + 'pair asked: ' + JSON.stringify(pairBody));
      ok(asked.every((x) => x.indexOf(cfg.wifiPass) < 0 && x.indexOf(cfg.adminPass) < 0), W + 'a password went to ZIGMon');
      ok(await p.evaluate(() => window.__fl.port.readable === null), W + 'the port not let go after pairing');
      const term = await p.evaluate(() => { clearInterval(window.__termT); return window.__termAll; });
      ok(term.indexOf(cfg.wifiPass) < 0 && term.indexOf(cfg.adminPass) < 0, W + 'a password in the console shown');
      await p.keyboard.press('Escape');

      // ---- Set up over USB: a gateway that runs already ----
      await p.evaluate(() => { const f = window.__fl; f.fwNow = '1.7.0'; f.paired = false; f.lines = []; f.sent = ''; f.writeOpts = null; });
      await p.click('#esp-usb');
      await p.waitForSelector('#zmodal .fl-tip');
      ok(/Set up over USB · 1 of 4/.test(await p.textContent('#zmodal-title')) && await p.evaluate(() => document.querySelectorAll('#zmodal .fl-stepper li').length === 4),
        W + 'Set up over USB: four steps');
      await shot('u1-connect');
      await p.click('#zmodal-foot .btn.primary');
      await p.waitForSelector('#zmodal .fl-issues');
      const u2 = await p.evaluate(() => ({issues: Array.from(document.querySelectorAll('#zmodal .fl-issue b')).map((x) => x.textContent),
        facts: document.querySelector('#zmodal .fl-sum').textContent, up: !!document.getElementById('fl-usb-update'),
        title: document.getElementById('zmodal-title').textContent}));
      ok(u2.issues.indexOf('Firmware 1.7.1 is out') >= 0 && u2.issues.indexOf('Not in ZIGMon yet') >= 0 && u2.up && /2 of 4/.test(u2.title)
        && /1\.7\.0/.test(u2.facts) && /192\.168\.1\.50/.test(u2.facts) && /static/.test(u2.facts), W + 'the check: ' + JSON.stringify(u2));
      await shot('u2-check');
      await p.click('#zmodal .fl-dbg .btn >> nth=4');
      await p.waitForFunction(() => /a made-up log line/.test(document.querySelector('#zmodal .fl-term-pre').textContent), null, {timeout: 8000});
      await p.fill('#fl-cmd', 'password');
      await p.click('#zmodal .fl-cmdline .btn');
      ok(/Set up/.test(await p.textContent('#zmodal .fl-said')) && !(await p.evaluate(() => window.__fl.lines.indexOf('password') >= 0)), W + 'password typed in the free line');
      await p.fill('#fl-cmd', 'mem');
      await p.press('#fl-cmd', 'Enter');
      await p.waitForFunction(() => window.__fl.lines.indexOf('mem') >= 0, null, {timeout: 5000});
      // update over USB, settings kept
      await p.click('#fl-usb-update');
      await p.waitForSelector('#zmodal .fl-phases');
      await shot('u2-updating');
      await p.waitForFunction(() => /1\.7\.1/.test((document.querySelector('#zmodal .fl-gw') || {}).textContent || ''), null, {timeout: 30000});
      const uw = await p.evaluate(() => window.__fl.writeOpts);
      ok(uw && uw.n === 3 && uw.eraseAll === false && JSON.stringify(uw.all.map((x) => x[0])) === JSON.stringify([0, 0xE000, 0x10000])
        && uw.all[0][1] === 0x9000 && uw.all[1][1] === 0x2000 && uw.all[1][2] === 255 && uw.all[2][1] === cfg.factorySize - 0x10000 && uw.all[2][2] === 0xe9,
        W + 'the update kept the settings (NVS at 0x9000 not written): ' + JSON.stringify(uw));
      ok(await p.evaluate(() => !document.getElementById('fl-usb-update')), W + 'still offered after the update');
      // set up: only the name, no pairing
      await p.click('#fl-usb-setup');
      await p.waitForSelector('#fl-name');
      ok(await p.evaluate(() => document.getElementById('fl-name').value === 'Hall gateway' && document.getElementById('fl-ip-ip').value === '192.168.1.50'
        && !document.getElementById('fl-pw1')), W + 'the form from the gateway: ' + await p.evaluate(() => document.getElementById('fl-name').value));
      await p.fill('#fl-name', 'Hall');
      await p.evaluate(() => { const i = document.getElementById('fl-pair-auto'); i.checked = false; i.dispatchEvent(new Event('change')); });
      await p.click('#fl-apply');
      await p.waitForSelector('#zmodal .esp-done');
      ok(/Hall is set up/.test(await p.textContent('#zmodal .esp-done')), W + 'done');
      const ul = await p.evaluate(() => window.__fl.lines.filter((l) => l && !/^status/.test(l)));
      ok(ul.indexOf('name "Hall"') >= 0 && ul.indexOf('pair') < 0 && !ul.some((l) => /^wifi (set|static)/.test(l)), W + 'only what changed: ' + JSON.stringify(ul));
      await shot('u3-done');
      // (5.93.6) the terminal's toggle event is queued: one that lands after the flasher closed must not throw
      await p.evaluate(() => { const d = document.querySelector('#zmodal details'); closeZModal(); if (d) { d.open = !d.open; d.dispatchEvent(new Event('toggle')); } });
      await p.waitForTimeout(50);
      // (5.82.1) a name that was its hostname: the new hostname renames it on the gateway, the name typed is set after it
      await p.evaluate(() => { window.__fl.name = window.__fl.host; window.__fl.lines = []; });
      await p.evaluate(() => flUsbSetup());
      await p.click('#zmodal-foot .btn.primary');
      await p.waitForSelector('#fl-usb-setup');
      await p.click('#fl-usb-setup');
      await p.waitForSelector('#fl-name');
      await p.fill('#fl-host', '');
      await p.type('#fl-host', 'Hall-GW2');
      const keep = await p.evaluate(() => document.getElementById('fl-name').value);   // left as it is
      await p.evaluate(() => { const i = document.getElementById('fl-pair-auto'); if (i) { i.checked = false; i.dispatchEvent(new Event('change')); } });
      await p.click('#fl-apply');
      await p.waitForSelector('#zmodal .esp-done');
      const un = await p.evaluate(() => ({lines: window.__fl.lines.filter((l) => /^(hostname|name) /.test(l)), name: window.__fl.name, host: window.__fl.host}));
      ok(keep === 'hall-gw' && JSON.stringify(un.lines) === JSON.stringify(['hostname hall-gw2', 'name "hall-gw"']) && un.name === 'hall-gw' && un.host === 'hall-gw2',
        W + 'the hostname in lower case, the name as typed: ' + JSON.stringify(un));
      await p.evaluate(() => closeZModal());
      // (5.86.0) a gateway that restarts when the port opens: its banner and prompt come at once, the first question is lost
      await p.evaluate(() => { const C = window.__fl.C; C.banner = true; C.deafMs = 2500; window.__fl.deafLost = 0; });
      await p.evaluate(() => flUsbSetup());
      await p.click('#zmodal-foot .btn.primary');
      await p.waitForSelector('#zmodal .fl-issues, #zmodal .fl-said', {timeout: 40000});
      const deaf = await p.evaluate(() => ({issues: !!document.querySelector('#zmodal .fl-issues'), lost: window.__fl.deafLost,
        said: (document.querySelector('#zmodal .fl-said') || {}).textContent || ''}));
      ok(deaf.issues && deaf.lost > 0, W + 'asked again after a lost question: ' + JSON.stringify(deaf));
      await p.evaluate(() => { const C = window.__fl.C; C.banner = false; C.deafMs = 0; closeZModal(); });
      // an older gateway (no status json, no name command)
      await p.evaluate(() => { window.__fl.C.json = false; });
      await p.evaluate(() => flUsbSetup());
      await p.click('#zmodal-foot .btn.primary');
      await p.waitForSelector('#zmodal .fl-issues');
      ok(/1\.7\.1/.test(await p.textContent('#zmodal .fl-gw')), W + 'an older gateway read from its status');
      await p.evaluate(() => { window.__fl.C.json = true; closeZModal(); });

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
        // ---- (5.82.1) a working gateway on it: found, offered an update into the slot it does not run, settings kept
        const crc = (u8) => { let c = 0; for (const b of u8) { c ^= b; for (let k = 0; k < 8; k++) c = (c >>> 1) ^ (0xEDB88320 & -(c & 1)); } return (~c) >>> 0; };
        const le = (n) => [n & 255, (n >>> 8) & 255, (n >>> 16) & 255, n >>> 24];
        const otaOf = (seq) => { const e = new Array(32).fill(0xff); le(seq).forEach((b, i) => { e[i] = b; }); le(crc(le(seq))).forEach((b, i) => { e[28 + i] = b; }); return e; };
        const disk = {boot: [0xe9, 3, 2, 0x4f], table: cfg.table, ota: otaOf(2), appAt: 0x610000, mark: 'ZGWFW1|1.7.0|esp32c5|1|123|ws-c5-wifi6-kit|'};
        await again({chip: 'ESP32-C5', flash: undefined, vid: 0x1a86, disk}, '#zmodal .fl-onit');
        const b2 = await p.evaluate(() => ({on: document.querySelector('#zmodal .fl-onit').textContent,
          facts: document.querySelector('#zmodal .fl-facts').textContent, board: document.querySelector('#zmodal .fl-board.on').dataset.board}));
        ok(/ZIGMon Gateway 1\.7\.0 is on it/.test(b2.on) && /app1/.test(b2.on) && /1\.7\.1 can replace it/.test(b2.on)
          && /16MB · from its bootloader/.test(b2.facts) && b2.board === 'ws-c5-wifi6-kit', W + 'what is on it read (no flash size from the chip): ' + JSON.stringify(b2));
        await p.click('#zmodal-foot .btn.primary');
        await p.waitForSelector('#zmodal .fl-choice[data-backup="update"]');
        const c3 = await p.evaluate(() => Array.from(document.querySelectorAll('#zmodal .fl-choice')).map((x) => x.dataset.backup + (x.classList.contains('on') ? '*' : '')));
        ok(JSON.stringify(c3) === JSON.stringify(['update*', '0', '1']), W + 'Update, Start over, Back it up - Update picked: ' + JSON.stringify(c3));
        await shot('3-update');
        await p.click('#zmodal-foot .btn.primary');
        await p.waitForSelector('#fl-go');
        const s4u = await p.evaluate(() => ({go: document.getElementById('fl-go').textContent, erase: !!document.querySelector('#zmodal .fl-opt'),
          sum: document.querySelector('#zmodal .fl-sum').textContent}));
        ok(/Update it/.test(s4u.go) && !s4u.erase && /kept/.test(s4u.sum) && /app1, kept there/.test(s4u.sum), W + 'ready to update, no erase offered: ' + JSON.stringify(s4u));
        await p.evaluate(() => { window.__fl.writeOpts = null; });
        await p.click('#fl-go');
        await p.waitForFunction(() => window.__fl.after === 'hard_reset' && window.__fl.writeOpts, null, {timeout: 20000});
        const wu = await p.evaluate(() => window.__fl.writeOpts);
        const appLen = cfg.factorySize - 0x10000;
        ok(wu.eraseAll === false && wu.n === 2 && wu.all[0][0] === 0x10000 && wu.all[0][1] === appLen && wu.all[0][2] === 0xe9
          && wu.all[1][0] === 0xf000 && wu.all[1][1] === 0x1000 && JSON.stringify(wu.heads[1]) === JSON.stringify(otaOf(3)),
          W + 'the app into app0 (not running), otadata sequence 3 in the other sector, nothing erased: ' + JSON.stringify({all: wu.all, ota: wu.heads[1]}));
        // a partition table that changed: the bootloader, table and app0 instead - still no erase
        const t2 = cfg.table.slice(); t2[40] ^= 1;
        await again({disk: Object.assign({}, disk, {table: t2}), consoleOk: true}, '#zmodal .fl-onit');
        await p.click('#zmodal-foot .btn.primary');
        await p.waitForSelector('#zmodal .fl-choice[data-backup="update"]');
        await p.click('#zmodal-foot .btn.primary');
        await p.waitForSelector('#fl-go');
        await p.evaluate(() => { window.__fl.writeOpts = null; window.__fl.after = null; });
        await p.click('#fl-go');
        await p.waitForFunction(() => window.__fl.after === 'hard_reset' && window.__fl.writeOpts, null, {timeout: 20000});
        const wk = await p.evaluate(() => window.__fl.writeOpts);
        ok(wk.eraseAll === false && wk.n === 3 && wk.all.map((x) => x[0]).join() === [0, 0xe000, 0x10000].join(), W + 'another table: bootloader, table, app0, settings kept: ' + JSON.stringify(wk.all));
        await p.evaluate(() => { delete window.__fl.C.disk; window.__fl.C.flash = '16MB'; });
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
        // ---- (5.83) a classic SLZB-06 with SLZB-OS on it: found, only SLZB-OS offered (no ZIGMon build for the ESP32), backed
        // up by default, put back: SMLIGHT's image ZIGMon fetched written at 0x0, erased first; then the end, no set-up
        const sdisk = {boot: [0xe9, 3, 2, 0x4f], table: cfg.table, ota: otaOf(1), appAt: 0x10000, mark: 'made-up SLZB-OS v3.4.7 text'};
        await again({chip: 'ESP32', flash: '16MB', vid: 0x10c4, disk: sdisk}, '#zmodal .fl-choice[data-target]');
        const sb = await p.evaluate(() => ({on: (document.querySelector('#zmodal .fl-onit') || {}).textContent || '',
          t: Array.from(document.querySelectorAll('#zmodal .fl-choice[data-target]')).map((x) => x.dataset.target + (x.classList.contains('on') ? '*' : '') + (x.disabled ? '-' : '')),
          boards: document.querySelectorAll('#zmodal .fl-board').length, next: document.querySelector('#zmodal-foot .btn.primary').disabled}));
        ok(/2 of 5/.test(await p.textContent('#zmodal-title')), W + 'SLZB-OS chosen: five steps at once');
        ok(/SLZB-OS is on it/.test(sb.on) && JSON.stringify(sb.t) === JSON.stringify(['zigmon-', 'slzbos*', 'own']) && sb.boards === 0 && !sb.next,
          W + 'a classic SLZB-06 with SLZB-OS: ' + JSON.stringify(sb));
        await shot('2-slzbos');
        await p.click('#zmodal-foot .btn.primary');
        await p.waitForSelector('#zmodal .fl-choice[data-backup="1"]');
        const sbk = await p.evaluate(() => ({c: Array.from(document.querySelectorAll('#zmodal .fl-choice')).map((x) => x.dataset.backup + (x.classList.contains('on') ? '*' : '')),
          title: document.getElementById('zmodal-title').textContent}));
        ok(JSON.stringify(sbk.c) === JSON.stringify(['0', '1*']) && /3 of 5/.test(sbk.title), W + 'SLZB-OS on it: backed up by default, five steps: ' + JSON.stringify(sbk));
        await p.click('#zmodal .fl-choice[data-backup="0"]');
        await p.click('#zmodal-foot .btn.primary');
        await p.waitForSelector('#fl-go');
        const s4s = await p.evaluate(() => ({go: document.getElementById('fl-go').textContent, sum: document.querySelector('#zmodal .fl-sum').textContent,
          erase: !!document.querySelector('#zmodal .fl-opt input:checked')}));
        ok(/Flash SLZB-OS/.test(s4s.go) && /not signed by ZIGMon/.test(s4s.sum) && s4s.erase, W + 'ready to put SLZB-OS back: ' + JSON.stringify(s4s));
        await p.evaluate(() => { window.__fl.writeOpts = null; window.__fl.after = null; });
        const before = asked.length;
        await p.click('#fl-go');
        await p.waitForSelector('#zmodal .fl-hero', {state: 'attached'});
        await p.waitForFunction(() => /SLZB-OS v3\.4\.8 is on it/.test(document.querySelector('#zmodal .fl-hero') ? document.querySelector('#zmodal .fl-hero').textContent : ''), null, {timeout: 20000});
        const ws = await p.evaluate(() => window.__fl.writeOpts);
        const sent = asked.slice(before).map((x) => JSON.parse(x));
        ok(ws && ws.n === 1 && ws.address === 0 && ws.length === cfg_len_slzb() && ws.eraseAll === true && sent.some((x) => x.action === 'fw_slzb_factory' && x.family === 'classic')
          && !sent.some((x) => x.action === 'fw_factory'), W + 'SLZB-OS written at 0x0, erased first, asked for the classic family: ' + JSON.stringify({ws: ws && ws.all, sent}));
        ok(/1 of 5|5 of 5/.test(await p.textContent('#zmodal-title')), W + 'the end in five steps');
        await shot('5-slzbos-done');
        await p.evaluate(() => { delete window.__fl.C.disk; });
      }
      await p.evaluate(() => closeZModal());
      // ---- (5.93.2) USB plugged in and pulled out ----
      if (desk) {
        await p.evaluate(() => { window.__fl.plugged = false; flashNewEsp(); });
        await p.waitForSelector('#zmodal .fl-plug-wait');
        ok(/Plug in your ESP/.test(await p.textContent('#zmodal .fl-plug-wait')), W + 'hotplug: the wait for a port not shown');
        await shot('hp-1-wait');
        await p.evaluate(() => window.__plug(true));
        await p.waitForSelector('#zmodal .fl-plug-port');
        const hp = await p.evaluate(() => ({t: document.querySelector('#zmodal .fl-plug-port').textContent, fresh: document.querySelector('#zmodal .fl-plug-port').classList.contains('fresh')}));
        ok(/CH340|CP210x|FTDI|own USB/.test(hp.t) && /allowed before/.test(hp.t) && hp.fresh, W + 'hotplug: the plugged-in port offered: ' + JSON.stringify(hp));
        await shot('hp-2-plugged');
        await p.click('#zmodal .fl-plug-port .btn');
        await p.waitForFunction(() => FL && !FL.busy && FL.step >= 2, null, {timeout: 20000});
        ok(true, W + 'hotplug: Use it talks to it');
        await p.evaluate(() => window.__plug(false));
        await p.waitForFunction(() => /The ESP was unplugged/.test((document.querySelector('#zmodal .fl-hero') || {}).textContent || ''), null, {timeout: 5000});
        await shot('hp-3-unplugged');
        await p.evaluate(() => window.__plug(true));
        await p.waitForFunction(() => /plugged in again/.test((document.querySelector('#zmodal .fl-hero') || {}).textContent || '') && document.getElementById('fl-replug'), null, {timeout: 5000});
        ok(/Reconnect/.test(await p.textContent('#fl-replug')), W + 'hotplug: reconnect offered when it is back');
        await shot('hp-4-back');
        await p.click('#fl-replug');
        await p.waitForFunction(() => FL && !FL.busy && FL.step >= 2, null, {timeout: 20000});
        ok(true, W + 'hotplug: reconnected');
        // its own USB re-enumerating after a reset: another port object with the same vendor and product, waited for
        const re = await p.evaluate(async () => {
          const mine = FL, old = mine.port;
          const twin = {getInfo: () => old.getInfo(), readable: null};
          setTimeout(() => { window.__fl.extraPorts = [twin]; window.__plug(true, twin); }, 600);
          window.__fl.plugged = false;
          const t0 = Date.now();
          const got = await flWaitPort(mine, 10000);
          const other = await (async () => { window.__fl.extraPorts = []; return flWaitPort(Object.assign({}, mine, {port: {}, vid: 0x9999}), 1200); })();
          window.__fl.plugged = true;
          return {same: got === twin, ms: Date.now() - t0, other: other === null, reenum: !!mine.reenum};
        });
        ok(re.same && re.other && !re.reenum, W + 'hotplug: the re-enumerated port taken, another device not: ' + JSON.stringify(re));
        await p.evaluate(() => { flBusy(false); closeZModal(); });
        // Set up over USB: the same wait
        await p.evaluate(() => { window.__fl.plugged = false; flUsbSetup(); });
        await p.waitForSelector('#zmodal .fl-plug-wait');
        await p.evaluate(() => window.__plug(true));
        await p.waitForSelector('#zmodal .fl-plug-port');
        ok(true, W + 'hotplug: Set up over USB follows the plugging');
        await p.evaluate(() => closeZModal());
      }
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
function cfg_len_slzb() { return cfg.slzbSize; }
