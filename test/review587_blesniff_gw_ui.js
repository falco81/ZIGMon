// The page half of test/review587_blesniff_gw_ui.py: the Bluetooth sniffer's page on the gateway's own web UI (module
// blesniff) against the web mock - nav, Devices (sort, filter, the sheet, Trust), Trackers, Activity, Security (Clear),
// Export (pcap, CSV), Settings (save), off / not running / no PSRAM, a phone's width.
// Prints one JSON line: {bad: [...], said: [...], checked: n}.
const { chromium } = require('playwright');
const fs = require('fs');
const cfg = JSON.parse(process.env.H_CFG);
const out = {bad: [], said: [], checked: 0};
const ok = (cond, what) => { out.checked++; if (!cond) out.bad.push(what); return cond; };
const wait = (ms) => new Promise((r) => setTimeout(r, ms));
fs.mkdirSync(cfg.shots, {recursive: true});
const base = (state) => 'http://127.0.0.1:' + cfg.ports[state];
const wide = () => document.documentElement.scrollWidth > innerWidth + 1;
const dbmOf = (t) => Number(String(t).replace('\u2212', '-').replace(/[^0-9.-]/g, ''));

async function tab(p, state, t) {
  await p.goto(base(state) + '/#/m/blesniff/' + t);
  await p.waitForSelector('#view .ws-card', {timeout: 15000});
  await wait(2600);   // the 2 s tick has the status and the tab's list
}
async function posts(p, state) {
  return p.evaluate(async (u) => (await (await fetch(u)).json()).posts, base(state) + '/api/m/blesniff/x/mock_posts');
}
const rows = () => Array.from(document.querySelectorAll('#view .ws-table tbody tr.ws-row')).map((tr) => {
  const td = tr.querySelectorAll('td');
  return {name: td[0].querySelector('.v').textContent, nameCls: td[0].querySelector('.v').className, sub: td[0].querySelector('.s').textContent,
    mac: td[1].querySelector('.v').textContent, kind: td[2].querySelector('.v').textContent, kindCls: td[2].querySelector('.v').className,
    sig: td[3].querySelector('.v').textContent, last: td[6].querySelector('.v').textContent};
});
const chip = () => { const c = document.querySelector('#view .ws-head .badge'); return c ? c.textContent + '/' + c.className : ''; };
const bannerText = () => { const b = document.querySelector('#view .bz-state .banner'); return b ? b.className + ': ' + b.textContent : ''; };

async function desktop(b) {
  const ctx = await b.newContext({viewport: {width: 1440, height: 1000}, colorScheme: 'dark', deviceScaleFactor: 2, acceptDownloads: true});
  const p = await ctx.newPage();
  const errors = [];
  p.on('pageerror', (e) => errors.push(String(e).slice(0, 300)));
  try {
    // ---- the nav entry, next to the Wi-Fi sniffer, a red dot (a critical alert of the last minutes)
    await tab(p, 'blesniff', 'devices');
    const nav = await p.evaluate(() => {
      const as = Array.from(document.querySelectorAll('#nav a'));
      const i = as.findIndex((a) => a.dataset.route === '/m/blesniff');
      const a = as[i];
      return a ? {text: a.textContent, prev: (as[i - 1] || {}).dataset.route, svg: !!a.querySelector('svg'), dot: (a.querySelector('.dot') || {}).className || '', on: a.classList.contains('on')} : null;
    });
    ok(nav && /Bluetooth sniffer/.test(nav.text) && nav.svg && nav.on, 'nav: the entry: ' + JSON.stringify(nav));
    ok(nav && nav.prev === '/m/wifisniff', 'nav: right after the Wi-Fi sniffer: ' + JSON.stringify(nav));
    ok(nav && /crit/.test(nav.dot), 'nav: a red dot with a recent critical alert: ' + JSON.stringify(nav));
    const tabs = await p.evaluate(() => Array.from(document.querySelectorAll('#view .ws-tabs button')).map((x) => x.textContent));
    ok(JSON.stringify(tabs) === JSON.stringify(['Devices', 'Trackers', 'Activity', 'Security', 'Export', 'Settings']), 'tabs: ' + JSON.stringify(tabs));
    const head = await p.evaluate(() => ({chip: (document.querySelector('#view .ws-head .badge') || {}).textContent, efr: !document.querySelector('#view .ws-head .badge.info').hidden,
      sub: (document.querySelector('#view .ws-head .ent-sub') || {}).textContent, stats: (document.querySelector('#view .ws-stats') || {}).textContent}));
    ok(head.chip === 'Listening' && head.efr && /EFR32 radio feeds it too/.test(head.sub), 'head: listening, the EFR32: ' + JSON.stringify(head));
    ok(/24 of 384/.test(head.stats) && /Trackers5/.test(head.stats) && /Randomised9/.test(head.stats), 'head: the stats: ' + head.stats);

    // ---- Devices: sorted by signal, strongest first
    let r = await p.evaluate(rows);
    ok(r.length === 24, 'devices: 24 rows: ' + r.length);
    const sig = r.map((x) => dbmOf(x.sig));
    ok(sig.every((v, i) => i === 0 || v <= sig[i - 1]), 'devices: strongest first: ' + sig.join(','));
    const tag = r.find((x) => x.mac === 'D2:41:8C:6E:19:A7');
    ok(tag && /crit-t/.test(tag.nameCls) && /badge crit/.test(tag.kindCls) && /Apple AirTag · separated/.test(tag.kind), 'devices: the separated AirTag marked: ' + JSON.stringify(tag));
    const keys = r.find((x) => x.name === 'Keys');
    ok(keys && /trusted/.test(keys.sub) && /badge ok/.test(keys.kindCls), 'devices: the trusted SmartTag: ' + JSON.stringify(keys));
    const ks = r.find((x) => x.mac === 'A4:C1:38:5B:2E:10');
    ok(ks && /yours: Kitchen sensor/.test(ks.sub) && /Xiaomi/.test(ks.sub), 'devices: one ZIGMon knows: ' + JSON.stringify(ks));
    const rp = r.find((x) => x.mac === '5A:3F:91:0C:7E:21');
    ok(rp && rp.name === '(no name)' && /randomised address/.test(rp.sub) && /dim/.test(rp.nameCls), 'devices: a nameless randomised one: ' + JSON.stringify(rp));
    await p.screenshot({path: cfg.shots + '/blesniff-devices-desktop.png', fullPage: true});
    // a click on Signal: weakest first
    await p.click('#view .ws-table th:nth-child(4)');
    r = await p.evaluate(rows);
    const sig2 = r.map((x) => dbmOf(x.sig));
    ok(sig2.every((v, i) => i === 0 || v >= sig2[i - 1]) && sig2[0] < sig2[sig2.length - 1], 'devices: Signal clicked, weakest first: ' + sig2.join(','));
    const thDir = await p.evaluate(() => document.querySelector('#view .ws-table th:nth-child(4)').dataset.dir);
    ok(thDir === 'asc', 'devices: the arrow: ' + thDir);
    await p.click('#view .ws-table th:nth-child(4)');
    // the filter
    await p.fill('#view .ws-filter', 'kitchen');
    await wait(150);
    r = await p.evaluate(rows);
    ok(r.length === 2 && r.every((x) => x.name === 'Kitchen sensor'), 'filter: kitchen: ' + JSON.stringify(r.map((x) => x.mac)));
    let cnt = await p.evaluate(() => document.querySelector('#view .ws-count').textContent);
    ok(cnt === '2 of 24', 'filter: the count: ' + cnt);
    await p.fill('#view .ws-filter', 'tracker');
    await wait(150);
    r = await p.evaluate(rows);
    ok(r.length === 2 && r.every((x) => /tracker/i.test(x.sub)), 'filter: tracker (the Tile and the Chipolo by their kind words): ' + JSON.stringify(r.map((x) => x.name)));
    await wait(2300);   // a tick: the filter stays
    r = await p.evaluate(rows);
    ok(r.length === 2 && (await p.inputValue('#view .ws-filter')) === 'tracker', 'filter: kept over a tick');
    await p.fill('#view .ws-filter', 'xx-nothing');
    await wait(150);
    const emp = await p.evaluate(() => (document.querySelector('#view .ws-empty') || {}).textContent);
    ok(emp === 'Nothing matches the filter.', 'filter: nothing: ' + emp);
    await p.fill('#view .ws-filter', '');
    await wait(150);

    // ---- a row's sheet, the Trust switch
    await p.click('#view .ws-table tr.ws-row:has-text("MX Anywhere 3")');
    await p.waitForSelector('#sheet:not([hidden]) .panel', {timeout: 5000});
    const sh = await p.evaluate(() => document.querySelector('#sheet .panel').textContent);
    ok(/MX Anywhere 3/.test(sh) && /E4:6C:9A:15:2B:70/.test(sh) && /HID \(0x1812\), Battery \(0x180F\)/.test(sh) && /Logitech/.test(sh) && /discoverable/.test(sh) && /4 dBm \(sent by the device\)/.test(sh),
      'sheet: everything heard: ' + sh.slice(0, 600));
    ok(/Trusted/.test(sh), 'sheet: the Trust switch');
    await p.screenshot({path: cfg.shots + '/blesniff-sheet-desktop.png'});
    await p.click('#sheet .bz-trust input.toggle');
    await wait(500);
    let ps = await posts(p, 'blesniff');
    ok(ps.some((x) => x.call === 'trust' && x.body.mac === 'E4:6C:9A:15:2B:70' && x.body.trusted === true), 'sheet: trust posted: ' + JSON.stringify(ps));
    await p.click('#sheet .actions button');
    await wait(2600);
    r = await p.evaluate(rows);
    const mx = r.find((x) => x.name === 'MX Anywhere 3');
    ok(mx && /trusted/.test(mx.sub), 'sheet: the row says trusted now: ' + JSON.stringify(mx));
    // the separated AirTag's sheet: the banner
    await p.click('#view .ws-table tr.ws-row:has-text("D2:41:8C:6E:19:A7")');
    await p.waitForSelector('#sheet:not([hidden]) .panel', {timeout: 5000});
    const sh2 = await p.evaluate(() => ({t: document.querySelector('#sheet .panel').textContent, crit: !!document.querySelector('#sheet .banner.crit')}));
    ok(sh2.crit && /Separated from its owner/.test(sh2.t) && /2\dm \d+s of the 20 min/.test(sh2.t), 'sheet: the separated AirTag: ' + sh2.t.slice(0, 500));
    await p.screenshot({path: cfg.shots + '/blesniff-sheet-airtag-desktop.png'});
    await p.keyboard.press('Escape');

    // ---- Trackers
    await p.click('#view .ws-tabs button[data-tab="trackers"]');
    await wait(2600);
    ok((await p.evaluate(() => location.hash)) === '#/m/blesniff/trackers', 'trackers: the address');
    const tr = await p.evaluate(() => Array.from(document.querySelectorAll('#view .bz-tracker')).map((c) => ({t: c.querySelector('.bz-tr-t').textContent,
      s: c.querySelector('.bz-tr-s').textContent, tone: c.dataset.tone, bar: c.querySelector('.bz-fol-bar i').style.width, fol: c.querySelector('.bz-fol-t').textContent,
      badges: Array.from(c.querySelectorAll('.badge')).map((x) => x.textContent + '/' + x.className)})));
    ok(tr.length === 5, 'trackers: five: ' + JSON.stringify(tr.map((x) => x.t)));
    ok(tr[0] && /D2:41:8C:6E:19:A7/.test(tr[0].s) && tr[0].tone === 'crit' && tr[0].bar === '100%' && /near for 26 of 20 min · following/.test(tr[0].fol)
      && tr[0].badges.some((x) => /separated\/badge crit/.test(x)), 'trackers: the separated AirTag first, following: ' + JSON.stringify(tr[0]));
    const fm = tr.find((x) => /E9:12:7B:44:0C:3D/.test(x.s));
    ok(fm && fm.bar === '40%' && /near for 8 of 20 min/.test(fm.fol) && fm.tone === '', 'trackers: the Find My accessory, 8 of 20 min: ' + JSON.stringify(fm));
    const kt = tr.find((x) => x.t === 'Keys');
    ok(kt && kt.tone === 'ok' && /no alert for it/.test(kt.fol) && kt.bar === '0%', 'trackers: the trusted one: ' + JSON.stringify(kt));
    const tl = tr.find((x) => /F1:3C/.test(x.s));
    ok(tl && tl.badges.some((x) => /^yours/.test(x)), 'trackers: the Tile ZIGMon knows: ' + JSON.stringify(tl));
    ok(!tr.some((x) => /MX Anywhere|Kitchen/.test(x.t)), 'trackers: only trackers');
    await p.screenshot({path: cfg.shots + '/blesniff-trackers-desktop.png', fullPage: true});

    // ---- Activity
    await p.click('#view .ws-tabs button[data-tab="activity"]');
    await wait(2600);
    const ac = await p.evaluate(() => ({charts: Array.from(document.querySelectorAll('#view .rs-chart')).map((s) => s.querySelectorAll('.rs-ch-line').length),
      tiles: Array.from(document.querySelectorAll('#view .rs-tile')).map((t) => t.querySelector('.rs-l').textContent + '=' + t.querySelector('.rs-v').textContent),
      kinds: document.querySelectorAll('#view .bz-kind').length, trk: Array.from(document.querySelectorAll('#view .bz-kind.trk .bz-kind-l')).map((x) => x.textContent),
      first: (document.querySelector('#view .bz-kind .bz-kind-l') || {}).textContent, scan: (document.querySelector('#view .bz-scan') || {}).textContent}));
    ok(ac.charts.length === 2 && ac.charts.every((n) => n === 1), 'activity: two charts with a line each: ' + JSON.stringify(ac.charts));
    ok(ac.tiles.length === 4 && /Adverts\/s now=\d+\.\d/.test(ac.tiles[0]) && ac.tiles[1] === 'Devices now=24' && ac.tiles[2] === 'Trackers=5', 'activity: the tiles: ' + JSON.stringify(ac.tiles));
    ok(ac.kinds === 19 && ac.trk.length === 5 && ac.first === 'Bluetooth device', 'activity: the kinds as bars, trackers amber: ' + JSON.stringify(ac));
    ok(/Scan duty100 %/.test(ac.scan) && /10 s \/ 10 s/.test(ac.scan) && /Passive/.test(ac.scan) && /Feeds the scanner/.test(ac.scan), 'activity: the scanner: ' + ac.scan);
    await p.screenshot({path: cfg.shots + '/blesniff-activity-desktop.png', fullPage: true});

    // ---- Security
    await p.click('#view .ws-tabs button[data-tab="security"]');
    await wait(2600);
    const se = await p.evaluate(() => ({kinds: Array.from(document.querySelectorAll('#view .ws-kind')).map((k) => k.textContent + (k.classList.contains('crit') ? '!' : '')),
      alerts: Array.from(document.querySelectorAll('#view .ws-alert')).map((a) => a.querySelector('.badge').textContent + ': ' + a.querySelector('.t').textContent)}));
    ok(JSON.stringify(se.kinds) === JSON.stringify(['1Tracker following!', '1Popup spam!', '1Name impersonation!', '1Advertising flood', '2New tracker']), 'security: the counters: ' + JSON.stringify(se.kinds));
    ok(se.alerts.length === 6 && /^Tracker following: Unknown AirTag \(separated from its owner\)/.test(se.alerts[0]) && /^Name impersonation: Something is using the name of your device "Kitchen sensor"/.test(se.alerts[1]),
      'security: the alerts, newest first: ' + JSON.stringify(se.alerts));
    await p.screenshot({path: cfg.shots + '/blesniff-security-desktop.png', fullPage: true});
    await p.click('#view .ws-alert-tools button');
    await p.waitForSelector('#sheet:not([hidden]) button.danger');
    await p.click('#sheet button.danger');
    await wait(2800);
    const se2 = await p.evaluate(() => ({n: document.querySelectorAll('#view .ws-alert').length, empty: (document.querySelector('#view .ws-alerts .empty') || {}).textContent || ''}));
    ok(se2.n === 0 && /No alerts/.test(se2.empty), 'security: cleared: ' + JSON.stringify(se2));
    ps = await posts(p, 'blesniff');
    ok(ps.some((x) => x.call === 'clear_alerts'), 'security: clear_alerts posted');

    // ---- Export: the pcap (the password, a one-time link) and the CSV
    await p.click('#view .ws-tabs button[data-tab="export"]');
    await wait(2600);
    const ex = await p.evaluate(() => ({text: document.querySelector('#view .bz-export').textContent,
      btns: Array.from(document.querySelectorAll('#view .bz-export button.primary')).map((x) => x.textContent + (x.disabled ? '(off)' : ''))}));
    ok(JSON.stringify(ex.btns) === JSON.stringify(['Download pcap', 'Download CSV']), 'export: both offered: ' + JSON.stringify(ex.btns));
    ok(/link type 251/.test(ex.text) && /CaptureOn/.test(ex.text) && /Adverts kept888/.test(ex.text) && /Ring buffer64 KB/.test(ex.text), 'export: the words: ' + ex.text.slice(0, 400));
    await p.screenshot({path: cfg.shots + '/blesniff-export-desktop.png', fullPage: true});
    await p.click('#view .bz-export button.primary:has-text("Download pcap")');
    await p.waitForSelector('#sheet:not([hidden]) input[type=password]');
    const pwText = await p.evaluate(() => document.querySelector('#sheet .panel').textContent);
    ok(/Download the Bluetooth capture/.test(pwText) && /Keep it private/.test(pwText), 'export: the password sheet: ' + pwText);
    await p.fill('#sheet input[type=password]', 'gateway pass 1');
    const [d1] = await Promise.all([p.waitForEvent('download', {timeout: 10000}), p.click('#sheet button.primary')]);
    const f1 = await d1.path();
    const pc = fs.readFileSync(f1);
    ok(/-ble-.*\.pcap$/.test(d1.suggestedFilename()) && pc.readUInt32LE(0) === 0xA1B2C3D4 && pc.readUInt32LE(20) === 251, 'export: the pcap (link type 251): ' + d1.suggestedFilename() + ' ' + pc.length);
    await wait(400);
    const [d2] = await Promise.all([p.waitForEvent('download', {timeout: 10000}), p.click('#view .bz-export button.primary:has-text("Download CSV")')]);
    const csv = fs.readFileSync(await d2.path(), 'utf8').trim().split(/\r?\n/);
    ok(/^bluetooth-devices-\d{8}-\d{4}\.csv$/.test(d2.suggestedFilename()), 'csv: the name: ' + d2.suggestedFilename());
    ok(csv.length === 25 && /^mac,address,name,vendor,company,kind,kind_words,tracker,separated,rssi/.test(csv[0]), 'csv: the header and 24 rows: ' + csv.length + ' ' + csv[0]);
    ok(csv.some((l) => /^D2:41:8C:6E:19:A7,static,,Apple,0x004C,airtag,Apple AirTag,1,1,/.test(l)), 'csv: the AirTag row: ' + csv.find((l) => /D2:41/.test(l)));
    ok(csv.some((l) => /^E4:6C:9A:15:2B:70,static,MX Anywhere 3,Logitech,0x01DA,hid,Keyboard \/ mouse,0,0,.*,0x1812 0x180F,4,1,.*,1,$/.test(l)), 'csv: the mouse (trusted now): ' + csv.find((l) => /E4:6C/.test(l)));
    ok(csv.some((l) => /Backpack Tile$/.test(l)), 'csv: the ZIGMon name');

    // ---- Settings: the groups, saved
    await p.click('#view .ws-tabs button[data-tab="settings"]');
    await wait(800);
    const st = await p.evaluate(() => ({groups: Array.from(document.querySelectorAll('#view .bz-sub-h')).map((x) => x.textContent),
      keys: Array.from(document.querySelectorAll('#view .bz-settings [data-key]')).map((x) => x.dataset.key)}));
    ok(JSON.stringify(st.groups) === JSON.stringify(['Scanning', 'Alerts', 'Privacy and capture']), 'settings: the groups: ' + JSON.stringify(st.groups));
    ok(['active', 'scan_window', 'scan_period', 'tracker_minutes', 'tracker_gap', 'spam_threshold', 'flood_threshold', 'alert_hold', 'new_alerts', 'learn', 'alerts_zigmon',
      'share_macs', 'pcap', 'trusted'].every((k) => st.keys.indexOf(k) >= 0) && st.keys.indexOf('enabled') < 0, 'settings: every field but enabled: ' + JSON.stringify(st.keys));
    await p.screenshot({path: cfg.shots + '/blesniff-settings-desktop.png', fullPage: true});
    await p.fill('#view .bz-settings [data-key="tracker_minutes"]', '30');
    await p.check('#view .bz-settings [data-key="active"]');
    await p.click('#view .bz-settings button[type=submit]');
    await wait(1200);
    ps = await posts(p, 'blesniff');
    const sv = ps.filter((x) => x.call === 'settings').pop();
    ok(sv && sv.body.tracker_minutes === 30 && sv.body.active === true && sv.body.trusted === 'C4:7A:10:3E:55:02' && !('enabled' in sv.body), 'settings: saved: ' + JSON.stringify(sv));
    await wait(2400);
    // the scan now active: the head says so; the tracker tab counts to 30 min
    const sub = await p.evaluate(() => document.querySelector('#view .ws-head .ent-sub').textContent);
    ok(/actively \(asking for names/.test(sub), 'settings: the head follows: ' + sub);
    await p.click('#view .ws-tabs button[data-tab="trackers"]');
    await wait(2600);
    const fol = await p.evaluate(() => document.querySelector('#view .bz-tracker .bz-fol-t').textContent);
    ok(/near for 26 of 30 min/.test(fol), 'settings: trackers count to the new minutes: ' + fol);
    ok(!await p.evaluate(wide), 'desktop: nothing wider than the window');

    // ---- off: the chip, the banner, Settings there, the switch on
    await tab(p, 'blesniff-off', 'devices');
    ok(/^Off\/badge plain/.test(await p.evaluate(chip)), 'off: the chip: ' + await p.evaluate(chip));
    ok(/banner info: The Bluetooth sniffer is off: switch it on above\./.test(await p.evaluate(bannerText)), 'off: the banner: ' + await p.evaluate(bannerText));
    ok((await p.evaluate(() => document.querySelector('#view .ws-empty').textContent)) === 'Nothing is heard while it is off.', 'off: the table says so');
    ok(await p.evaluate(() => document.querySelector('#view .ws-stats').hidden), 'off: no stats');
    await p.screenshot({path: cfg.shots + '/blesniff-off-desktop.png', fullPage: true});
    for (const t of ['trackers', 'activity', 'security', 'export']) {
      await p.click('#view .ws-tabs button[data-tab="' + t + '"]');
      await wait(400);
      ok(/off: switch it on above/.test(await p.evaluate(bannerText)), 'off: ' + t + ': the banner');
    }
    const dlOff = await p.evaluate(() => Array.from(document.querySelectorAll('#view .bz-export button.primary')).map((x) => x.disabled));
    ok(dlOff.every(Boolean), 'off: nothing to download: ' + JSON.stringify(dlOff));
    await p.click('#view .ws-tabs button[data-tab="settings"]');
    await wait(400);
    ok(await p.evaluate(() => document.querySelectorAll('#view .bz-settings [data-key]').length) === 14, 'off: Settings still there');
    const nv = await p.evaluate(() => { const a = document.querySelector('#nav a[data-route="/m/blesniff"]'); return {off: a.classList.contains('off'), dot: !!a.querySelector('.dot')}; });
    ok(nv.off && !nv.dot, 'off: the nav entry dimmed, no dot: ' + JSON.stringify(nv));
    await p.click('#view input.toggle');   // the module's switch
    await wait(3200);
    ok(/^Listening/.test(await p.evaluate(chip)), 'off: switched on, listening: ' + await p.evaluate(chip));
    ps = await posts(p, 'blesniff-off');
    ok(ps.some((x) => x.call === 'enabled' && x.body.enabled === true), 'off: enabled posted');

    // ---- not running
    await tab(p, 'blesniff-wait', 'devices');
    ok(/^Not running\/badge warn/.test(await p.evaluate(chip)), 'wait: the chip: ' + await p.evaluate(chip));
    ok(/banner warn: Not running: waiting for the Bluetooth scanner/.test(await p.evaluate(bannerText)), 'wait: the banner: ' + await p.evaluate(bannerText));
    ok(/^Waiting for the Bluetooth scanner/.test(await p.evaluate(() => document.querySelector('#view .ws-head .ent-sub').textContent)), 'wait: the head');
    await p.screenshot({path: cfg.shots + '/blesniff-not-running-desktop.png', fullPage: true});

    // ---- no PSRAM: no capture, CSV still; a green dot (no alert)
    await tab(p, 'blesniff-nopsram', 'export');
    const np = await p.evaluate(() => ({text: document.querySelector('#view .bz-export').textContent, btns: Array.from(document.querySelectorAll('#view .bz-export button.primary')).map((x) => x.disabled),
      dot: (document.querySelector('#nav a[data-route="/m/blesniff"] .dot') || {}).className}));
    ok(/no PSRAM: no room for a capture/.test(np.text) && np.btns[0] && !np.btns[1], 'no PSRAM: no pcap, CSV: ' + JSON.stringify(np));
    ok(/dot ok/.test(np.dot || ''), 'nav: a green dot when on and quiet: ' + np.dot);
    ok(/24 of 48/.test(await p.evaluate(() => document.querySelector('#view .ws-stats').textContent)), 'no PSRAM: 48 devices');
    ok(!errors.length, 'desktop: page errors: ' + errors.join(' | '));
  } finally {
    await ctx.close();
  }
}

async function phone(b) {
  const ctx = await b.newContext({viewport: {width: 390, height: 844}, colorScheme: 'dark', deviceScaleFactor: 2, isMobile: true, hasTouch: true});
  const p = await ctx.newPage();
  const errors = [];
  p.on('pageerror', (e) => errors.push(String(e).slice(0, 300)));
  try {
    for (const t of ['devices', 'trackers', 'activity', 'security', 'export', 'settings']) {
      await tab(p, 'blesniff', t);
      ok(!await p.evaluate(wide), 'phone: ' + t + ': nothing wider than the window (' + await p.evaluate(() => document.documentElement.scrollWidth) + ')');
      const spill = await p.evaluate(() => Array.from(document.querySelectorAll('#view .ws-card')).filter((c) => c.getBoundingClientRect().right > innerWidth + 1).length);
      ok(spill === 0, 'phone: ' + t + ': every card inside the window: ' + spill);
      await p.screenshot({path: cfg.shots + '/blesniff-' + t + '-phone.png', fullPage: true});
    }
    // the table scrolls in its box; the signal column visible without scrolling
    await tab(p, 'blesniff', 'devices');
    const vis = await p.evaluate(() => {
      const th = document.querySelector('#view .ws-table th:nth-child(4)'), box = document.querySelector('#view .ws-tw').getBoundingClientRect();
      return {sig: th.getBoundingClientRect().right <= box.right + 1, hidden: getComputedStyle(document.querySelector('#view .ws-table th:nth-child(2)')).display};
    });
    ok(vis.sig && vis.hidden === 'none', 'phone: the signal in sight, the address hidden: ' + JSON.stringify(vis));
    await p.tap('#view .ws-table tr.ws-row:has-text("Keys")');
    await p.waitForSelector('#sheet:not([hidden]) .panel', {timeout: 5000});
    ok(!await p.evaluate(wide), 'phone: the sheet fits');
    await p.screenshot({path: cfg.shots + '/blesniff-sheet-phone.png'});
    ok(!errors.length, 'phone: page errors: ' + errors.join(' | '));
  } finally {
    await ctx.close();
  }
}

(async () => {
  const b = await chromium.launch();
  try {
    await desktop(b);
    await phone(b);
  } catch (e) {
    out.bad.push('the run: ' + String(e).slice(0, 800));
  } finally {
    await b.close();
    console.log(JSON.stringify(out));
  }
})();
