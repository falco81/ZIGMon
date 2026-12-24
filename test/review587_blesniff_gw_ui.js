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
    tags: Array.from(td[0].querySelectorAll('.own-tag')).map((x) => x.className.replace('own-tag ', '') + ':' + x.textContent + (x.querySelector('svg') ? '+icon' : '')),
    reading: (td[2].querySelector('.s') || {}).textContent || '',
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
    ok(keys && JSON.stringify(keys.tags) === '["trusted:Trusted+icon"]' && !/trusted/.test(keys.sub) && /badge ok/.test(keys.kindCls), 'devices: the trusted SmartTag: a Trusted tag: ' + JSON.stringify(keys));
    const ks = r.find((x) => x.mac === 'A4:C1:38:5B:2E:10');
    ok(ks && JSON.stringify(ks.tags) === '["yours:Yours+icon"]' && /^in ZIGMon \(Bluetooth\) · Xiaomi/.test(ks.sub) && !/yours/.test(ks.sub), 'devices: one ZIGMon knows: the Yours tag, its ZIGMon line: ' + JSON.stringify(ks));
    const tile = r.find((x) => x.mac === 'F1:3C:2A:9B:70:44');
    ok(tile && tile.name === 'Tile' && /^in ZIGMon: Backpack Tile \(Bluetooth\)/.test(tile.sub) && tile.tags[0] === 'yours:Yours+icon', 'devices: ZIGMon\'s name for it: ' + JSON.stringify(tile));
    const bal = r.find((x) => x.mac === '38:1F:8D:22:B0:5E');
    ok(bal && bal.tags[0] === 'yours:Yours+icon' && /^BLE sensor here: Balcony climate/.test(bal.sub) && /^25\.1 °C · 51 %/.test(bal.reading), 'devices: a sensor set up here: Yours, its reading: ' + JSON.stringify(bal));
    const gvr = r.find((x) => x.mac === 'A4:C1:38:9E:44:F1');
    ok(gvr && gvr.reading === '22.5 °C · 45 % · 89 %' && !gvr.tags.length, 'devices: a neighbour\'s Govee: its reading, no tag: ' + JSON.stringify(gvr));
    const enc = r.find((x) => x.mac === '7C:C6:B6:61:0A:2D');
    ok(enc && enc.reading === 'encrypted', 'devices: an encrypted one says so: ' + JSON.stringify(enc));
    ok(r.filter((x) => x.tags.length).length === 4, 'devices: four tagged (three yours, one trusted): ' + JSON.stringify(r.filter((x) => x.tags.length).map((x) => x.mac)));
    const tagStyle = await p.evaluate(() => { const t = document.querySelector('#view .ws-table .own-tag.yours'); const c = getComputedStyle(t); return {color: c.color, radius: c.borderRadius, h: t.getBoundingClientRect().height}; });
    ok(tagStyle.color === 'rgb(86, 211, 100)' && parseFloat(tagStyle.radius) >= 10 && tagStyle.h >= 18 && tagStyle.h <= 24, 'devices: the Yours tag is a green pill: ' + JSON.stringify(tagStyle));
    // (23.8) All / Yours / Others
    const who = async (v) => { await p.click('#view .bz-who button[data-v="' + v + '"]'); await wait(150); return p.evaluate(rows); };
    const whoN = await p.evaluate(() => Array.from(document.querySelectorAll('#view .bz-who button')).map((b) => b.textContent + (b.classList.contains('on') ? '*' : '')));
    ok(JSON.stringify(whoN) === '["All24*","Yours4","Others20"]', 'filter: All / Yours / Others with their counts: ' + JSON.stringify(whoN));
    let wr = await who('yours');
    ok(wr.length === 4 && wr.every((x) => x.tags.length), 'filter: yours only: ' + JSON.stringify(wr.map((x) => x.name)));
    ok((await p.evaluate(() => document.querySelector('#view .ws-count').textContent)) === '4', 'filter: the count follows');
    await wait(2300);
    wr = await p.evaluate(rows);
    ok(wr.length === 4, 'filter: yours kept over a tick: ' + wr.length);
    await p.screenshot({path: cfg.shots + '/blesniff-yours-desktop.png'});
    wr = await who('others');
    ok(wr.length === 20 && wr.every((x) => !x.tags.length), 'filter: the others: ' + wr.length);
    wr = await who('all');
    ok(wr.length === 24, 'filter: all again');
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
    ok(/MX Anywhere 3/.test(sh) && /E4:6C:9A:15:2B:70/.test(sh) && /HID \(0x1812\), Battery \(0x180F\)/.test(sh) && /Logitech/.test(sh) && /discoverable/.test(sh) && /TX power4dBmsent by the device/.test(sh),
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
    ok(mx && JSON.stringify(mx.tags) === '["trusted:Trusted+icon"]', 'sheet: the row has the Trusted tag now: ' + JSON.stringify(mx));
    // the separated AirTag's sheet: the banner
    await p.click('#view .ws-table tr.ws-row:has-text("D2:41:8C:6E:19:A7")');
    await p.waitForSelector('#sheet:not([hidden]) .panel', {timeout: 5000});
    const sh2 = await p.evaluate(() => ({t: document.querySelector('#sheet .panel').textContent, crit: !!document.querySelector('#sheet .banner.crit')}));
    ok(sh2.crit && /Separated from its owner/.test(sh2.t) && /Near for2\dm \d+sa tracker alert after 20 min/.test(sh2.t), 'sheet: the separated AirTag: ' + sh2.t.slice(0, 900));
    await p.screenshot({path: cfg.shots + '/blesniff-sheet-airtag-desktop.png'});
    await p.keyboard.press('Escape');

    // ---- (23.7) the sheet: what the advertisements say - readings as tiles, beacons, encrypted without a key, raw
    const sheet = async (mac) => {
      await p.click('#view .ws-table tr.ws-row:has-text("' + mac + '")');
      await p.waitForSelector('#sheet:not([hidden]) .bz-sec', {timeout: 5000});
      await wait(400);
      return p.evaluate(() => ({secs: Array.from(document.querySelectorAll('#sheet .bz-sec-h')).map((x) => x.textContent),
        tiles: Array.from(document.querySelectorAll('#sheet .bz-sec')).filter((x) => /Readings|Beacon/.test(x.querySelector('.bz-sec-h').textContent))
          .flatMap((x) => Array.from(x.querySelectorAll('.bz-tile')).map((t) => t.querySelector('.bz-tile-l').textContent + '=' + t.querySelector('.bz-tile-v').textContent + (t.querySelector('.bz-tile-ic svg') ? '' : '!noicon'))),
        tags: Array.from(document.querySelectorAll('#sheet .bz-sh-sub .own-tag')).map((x) => x.textContent),
        enc: (document.querySelector('#sheet .bz-enc') || {}).textContent || '', dec: !!document.querySelector('#sheet .bz-dec'),
        evs: Array.from(document.querySelectorAll('#sheet .bz-evs .chip')).map((x) => x.textContent), text: document.querySelector('#sheet .panel').textContent,
        hex: Array.from(document.querySelectorAll('#sheet .bz-raw > .bz-hex')).map((x) => x.textContent)}));
    };
    let ds = await sheet('38:1F:8D:22:B0:5E');
    ok(JSON.stringify(ds.secs) === '["Readings","Identity","Signal","Raw advertisements"]', 'sheet: the BTHome thermometer\'s sections: ' + JSON.stringify(ds.secs));
    ok(JSON.stringify(ds.tiles) === '["Temperature=25.06°C","Humidity=50.55%","Battery=93%","Window=On"]', 'sheet: its readings as tiles: ' + JSON.stringify(ds.tiles));
    ok(JSON.stringify(ds.evs) === '["Button 1: press"]' && /BTHome v2 · packet 42/.test(ds.text) && !ds.enc, 'sheet: its button and packet id: ' + JSON.stringify(ds.evs));
    ok(JSON.stringify(ds.tags) === '["Yours"]' && /YoursYour BLE sensor on this gateway: Balcony climate/.test(ds.text), 'sheet: yours (set up here): ' + JSON.stringify(ds.tags));
    ok(ds.hex.length === 1 && /^02 01 06 10 09/.test(ds.hex[0]) && /Service data 0xFCD2 · BTHome40 00 2A/.test(ds.text) && /flags 0x06 \(LE general discoverable, BR\/EDR not supported\)/.test(ds.text),
      'sheet: the raw advertisement and its service data: ' + JSON.stringify(ds.hex));
    ok(/Signal now−\d+dBmaverage −\d+ dBm/.test(ds.text) && /Strongest/.test(ds.text) && /Adverts0\.3\/s/.test(ds.text), 'sheet: the signal tiles: ' + ds.text.slice(0, 1600));
    ps = await posts(p, 'blesniff');
    ok(ps.some((x) => x.call === 'device' && x.body.mac === '38:1F:8D:22:B0:5E'), 'sheet: x/device asked for it');
    await p.screenshot({path: cfg.shots + '/blesniff-sheet-readings-desktop.png'});
    await p.keyboard.press('Escape');
    ds = await sheet('D5:4F:2A:61:0C:88');
    ok(ds.tiles.indexOf('Pressure=1000.44hPa') >= 0 && ds.tiles.indexOf('Acceleration Y=−0.004g') >= 0 && ds.tiles.indexOf('Battery=2.977V') >= 0 && ds.tiles.length === 9 && /Ruuvi RAWv2 \(format 5\) · RuuviTag · packet 205/.test(ds.text),
      'sheet: the Ruuvi: ' + JSON.stringify(ds.tiles));
    ok(!ds.tags.length, 'sheet: not yours: no tag');
    await p.keyboard.press('Escape');
    ds = await sheet('7C:C6:B6:61:0A:2D');
    ok(/Encrypted \(BTHome\) – no key on this gateway/.test(ds.enc) && !ds.tiles.length && !ds.dec && /other people's encrypted data stays encrypted/.test(ds.enc), 'sheet: encrypted without a key: nothing decoded: ' + ds.enc);
    await p.screenshot({path: cfg.shots + '/blesniff-sheet-encrypted-desktop.png'});
    await p.keyboard.press('Escape');
    ds = await sheet('E2:5B:09:73:41:C8');
    ok(ds.secs[0] === 'Beacon · Eddystone TLM (telemetry)' && JSON.stringify(ds.tiles) === '["Battery=3.00V","Temperature=21.5°C","Adverts sent=12345","Uptime=16m 40s"]', 'sheet: the Eddystone TLM: ' + JSON.stringify(ds));
    ok(ds.hex.length === 2 && /Last advertisement with data/.test(ds.text), 'sheet: the last advertisement and the last with data: ' + JSON.stringify(ds.hex));
    await p.keyboard.press('Escape');
    ds = await sheet('F7:01:2C:90:3D:5A');
    ok(/UUID11111111-1111-1111-1111-111111111111/.test(ds.text) && /Major1/.test(ds.text) && /Minor2/.test(ds.text) && /Measured power−59 dBm at 1 m/.test(ds.text), 'sheet: the iBeacon: ' + ds.text.slice(0, 600));
    await p.keyboard.press('Escape');
    ds = await sheet('A4:C1:38:5B:2E:10');
    ok(JSON.stringify(ds.tags) === '["Yours"]' && /YoursAlready added on Hall gateway as Kitchen sensor/.test(ds.text) && ds.tiles[0] === 'Temperature=21.4°C', 'sheet: one ZIGMon has: ' + JSON.stringify(ds.tags));
    await p.keyboard.press('Escape');

    // ---- Trackers
    await p.click('#view .ws-tabs button[data-tab="trackers"]');
    await wait(2600);
    ok((await p.evaluate(() => location.hash)) === '#/m/blesniff/trackers', 'trackers: the address');
    const tr = await p.evaluate(() => Array.from(document.querySelectorAll('#view .bz-tracker')).map((c) => ({t: c.querySelector('.bz-tr-t').textContent,
      s: c.querySelector('.bz-tr-s').textContent, tone: c.dataset.tone, bar: c.querySelector('.bz-fol-bar i').style.width, fol: c.querySelector('.bz-fol-t').textContent,
      badges: Array.from(c.querySelectorAll('.badge')).map((x) => x.textContent + '/' + x.className), tags: Array.from(c.querySelectorAll('.own-tag')).map((x) => x.textContent)})));
    ok(tr.length === 5, 'trackers: five: ' + JSON.stringify(tr.map((x) => x.t)));
    ok(tr[0] && /D2:41:8C:6E:19:A7/.test(tr[0].s) && tr[0].tone === 'crit' && tr[0].bar === '100%' && /near for 26 of 20 min · following/.test(tr[0].fol)
      && tr[0].badges.some((x) => /separated\/badge crit/.test(x)), 'trackers: the separated AirTag first, following: ' + JSON.stringify(tr[0]));
    const fm = tr.find((x) => /E9:12:7B:44:0C:3D/.test(x.s));
    ok(fm && fm.bar === '40%' && /near for 8 of 20 min/.test(fm.fol) && fm.tone === '', 'trackers: the Find My accessory, 8 of 20 min: ' + JSON.stringify(fm));
    const kt = tr.find((x) => x.t === 'Keys');
    ok(kt && kt.tone === 'ok' && /no alert for it/.test(kt.fol) && kt.bar === '0%', 'trackers: the trusted one: ' + JSON.stringify(kt));
    const tl = tr.find((x) => /F1:3C/.test(x.s));
    ok(tl && tl.tags.join() === 'Yours', 'trackers: the Tile ZIGMon knows: its Yours tag: ' + JSON.stringify(tl));
    ok(kt && kt.tags.join() === 'Trusted', 'trackers: the trusted one: its Trusted tag: ' + JSON.stringify(kt));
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
    // (23.8) Your devices from ZIGMon
    const zm = await p.evaluate(() => { const c = document.querySelector('#view .bz-zm'); return c ? {text: c.textContent, none: c.classList.contains('none'),
      kinds: Array.from(c.querySelectorAll('.bz-zm-k')).map((k) => k.textContent), chips: Array.from(c.querySelectorAll('.bz-zm-heard .chip')).map((k) => k.textContent)} : null; });
    ok(zm && !zm.none && /^Your devices from ZIGMon23 devices, updated 4 min ago/.test(zm.text), 'settings: the ZIGMon card: ' + JSON.stringify(zm));
    ok(zm && JSON.stringify(zm.kinds) === '["2Gateways","12Zigbee","6Shelly","3BLE sensors"]', 'settings: by kind: ' + JSON.stringify(zm && zm.kinds));
    ok(zm && JSON.stringify(zm.chips) === '["2 of them heard over Bluetooth in the last minute","3 of the devices heard now are yours"]', 'settings: heard here: ' + JSON.stringify(zm && zm.chips));
    await p.click('#view .bz-zm button');
    await wait(800);
    ps = await posts(p, 'blesniff');
    ok(ps.some((x) => x.call === 'known_refresh'), 'settings: Refresh now posts known_refresh');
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
    // nothing from ZIGMon yet: the card says so
    await tab(p, 'blesniff-empty', 'settings');
    const zn = await p.evaluate(() => { const c = document.querySelector('#view .bz-zm'); return c ? {text: c.textContent, none: c.classList.contains('none'), kinds: c.querySelector('.bz-zm-kinds').hidden} : null; });
    ok(zn && zn.none && zn.kinds && /not received yet/.test(zn.text) && /by itself once this gateway is paired/.test(zn.text), 'settings: no list from ZIGMon yet: ' + JSON.stringify(zn));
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
    await p.keyboard.press('Escape');
    await p.tap('#view .ws-table tr.ws-row:has-text("Ruuvi 4F2A")');
    await p.waitForSelector('#sheet:not([hidden]) .bz-tile', {timeout: 5000});
    await wait(400);
    const ph = await p.evaluate(() => { const pn = document.querySelector('#sheet .panel').getBoundingClientRect(); const ts = Array.from(document.querySelectorAll('#sheet .bz-tile'));
      return {fits: ts.every((t) => t.getBoundingClientRect().right <= pn.right + 1 && t.getBoundingClientRect().left >= pn.left - 1), n: ts.length,
        cols: new Set(ts.slice(0, 4).map((t) => Math.round(t.getBoundingClientRect().left))).size}; });
    ok(ph.fits && ph.n >= 9 && ph.cols === 2 && !await p.evaluate(wide), 'phone: the readings as two columns of tiles, inside the sheet: ' + JSON.stringify(ph));
    await p.screenshot({path: cfg.shots + '/blesniff-sheet-readings-phone.png'});
    await p.keyboard.press('Escape');
    const pz = await p.evaluate(() => Array.from(document.querySelectorAll('#view .bz-who button')).map((b) => b.getBoundingClientRect().right <= innerWidth));
    ok(pz.length === 3 && pz.every(Boolean), 'phone: All / Yours / Others in sight: ' + JSON.stringify(pz));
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
