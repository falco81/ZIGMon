// The page half of test/review5601_esp32_blenames.py: Find nearby (BLE presence) and Find sensors (BLE
// sensors) on the gateway's own page, at a desktop's width and a phone's, with screenshots into cfg.shots.
// Prints one JSON line: {bad: [...], said: [...], checked: n}.
const { chromium } = require('playwright');
const fs = require('fs');
const cfg = JSON.parse(process.env.H_CFG);
const out = {bad: [], said: [], checked: 0};
const ok = (cond, what) => { out.checked++; if (!cond) out.bad.push(what); return cond; };
const wait = (ms) => new Promise((r) => setTimeout(r, ms));
fs.mkdirSync(cfg.shots, {recursive: true});

const rows = () => Array.from(document.querySelectorAll('.learn-list .item.bt-row')).map((r) => ({
  title: (r.querySelector('.t') || {}).textContent,
  sub: Array.from(r.querySelectorAll('.bt-main > .s')).map((s) => s.textContent).join(' | '),
  chips: Array.from(r.querySelectorAll('.chip')).map((c) => c.textContent),
  warnChips: Array.from(r.querySelectorAll('.chip.warn')).map((c) => c.textContent),
  icon: (r.querySelector('.bt-ic') || {}).className || '',
  rot: r.classList.contains('rot'), anon: r.classList.contains('anon'),
  opacity: getComputedStyle(r).opacity,
  add: (Array.from(r.querySelectorAll('button')).find((b) => /Add/.test(b.textContent)) || {}).className || '',
  known: (r.querySelector('.badge') || {}).textContent || '',
  vals: (r.querySelector('.s.vals') || {}).textContent || '',
  rssi: parseInt((Array.from(r.querySelectorAll('.bt-main > .s')).map((s) => s.textContent).join(' ').match(/(-\d+) dBm/) || [0, 0])[1], 10),
}));

async function openLearn(p, mod, button) {
  await p.goto(cfg.base + '/#/m/' + mod);
  await p.waitForFunction((t) => Array.from(document.querySelectorAll('button')).some((b) => b.textContent.trim() === t), button, {timeout: 15000});
  await p.evaluate((t) => Array.from(document.querySelectorAll('button')).find((b) => b.textContent.trim() === t).click(), button);
  await p.waitForFunction(() => /found( \(\d+ hidden\))?\./.test((document.querySelector('#sheet .help') || {}).textContent || ''), null, {timeout: 20000});
  await wait(300);
}

(async () => {
  const b = await chromium.launch();
  for (const vw of [[1440, 1000, 'desktop'], [390, 860, 'phone']]) {
    const ctx = await b.newContext({viewport: {width: vw[0], height: vw[1]}, colorScheme: 'dark'});
    const p = await ctx.newPage();
    const errors = [];
    p.on('pageerror', (e) => errors.push(String(e).slice(0, 300)));
    p.on('console', (m) => { if (m.type() === 'error') errors.push(m.text().slice(0, 300)); });
    const W = vw[2] + ': ';
    // ---- Find nearby
    await openLearn(p, 'blepresence', 'Find nearby');
    let r = await p.evaluate(rows);
    const by = (t) => r.find((x) => x.title === t) || {};
    ok(r.length === 13, W + 'thirteen rows: ' + r.length);
    ok(r.every((x, i) => i === 0 || r[i - 1].rssi >= x.rssi), W + 'sorted by signal: ' + r.map((x) => x.rssi));
    const iphone = by('Apple device (nearby info)');
    ok(iphone.rot && iphone.opacity < 0.7 && iphone.warnChips.includes('rotating address') && /phone/.test(iphone.icon), W + 'the iPhone: ' + JSON.stringify(iphone));
    ok(/4E:8A:13:C2:77:01/.test(iphone.sub) && /-57 dBm/.test(iphone.sub), W + 'the MAC below the title: ' + iphone.sub);
    ok(iphone.chips.includes('Apple') && iphone.chips.includes('TX 12 dBm'), W + 'iPhone chips: ' + iphone.chips);
    ok(!/primary/.test(iphone.add), W + 'a rotating row\'s Add is not the primary button');
    const pods = by('AirPods Pro');
    ok(pods.rot && /headphones|audio/.test(pods.icon), W + 'AirPods: ' + JSON.stringify(pods));
    const tag = by('AirTag / Find My');
    ok(!tag.rot && /c-tag/.test(tag.icon) && /away from its owner/.test(tag.vals) && tag.chips.includes('static address'), W + 'the AirTag: ' + JSON.stringify(tag));
    const pc = by('Windows PC');
    ok(pc.rot && /c-computer/.test(pc.icon) && pc.chips.includes('Microsoft'), W + 'the PC: ' + JSON.stringify(pc));
    const atc = by('ATC_5A210F');
    ok(/c-sensor/.test(atc.icon) && atc.chips.includes('Thermometer (PVVX)') && atc.chips.includes('Xiaomi') && atc.chips.includes('public address')
       && atc.chips.includes('Environmental sensing') && /22\.5 °C/.test(atc.vals) && /primary/.test(atc.add), W + 'the PVVX thermometer: ' + JSON.stringify(atc));
    const tile = by('Tile');
    ok(/added: Car keys/.test(tile.known) && tile.chips.includes('Tile tracker'), W + 'the Tile: ' + JSON.stringify(tile));
    const govee = by('GVH5075_4107');
    ok(govee.chips.includes('Govee') && govee.chips.includes('Thermometer (Govee H5075)'), W + 'the Govee: ' + JSON.stringify(govee));
    const keys = by('Desk Keys');
    ok(/c-keyboard/.test(keys.icon) && keys.chips.includes('Keyboard') && keys.chips.includes('HID'), W + 'the keyboard: ' + JSON.stringify(keys));
    const anon = by('Unknown device');
    ok(anon.anon && anon.chips.includes('maker 0x0F2C') && anon.chips.includes('static address') && /c-unknown/.test(anon.icon), W + 'the unnamed device: ' + JSON.stringify(anon));
    const beacons = r.filter((x) => x.title === 'iBeacon');
    ok(beacons.length === 2 && beacons.every((x) => /c-beacon/.test(x.icon) && !x.chips.includes('Apple') && !x.rot), W + 'the iBeacons: ' + JSON.stringify(beacons));
    ok(/fda50693-a4e2-4fb1-afcf-c6eb07647825/.test(beacons[0].sub) && /major 10 · minor 7/.test(beacons[0].sub), W + 'the iBeacon line: ' + beacons[0].sub);
    const st = await p.evaluate(() => ({ over: document.documentElement.scrollWidth > innerWidth + 1, list: (() => { const l = document.querySelector('.learn-list'); return l.scrollWidth > l.clientWidth + 1; })() }));
    ok(!st.over && !st.list, W + 'wider than the window: ' + JSON.stringify(st));
    await p.screenshot({path: cfg.shots + '/' + vw[2] + '-find-nearby.png'});
    // the filter
    await p.evaluate(() => { const t = document.querySelector('.learn-filter input'); t.click(); });
    await wait(200);
    r = await p.evaluate(rows);
    const titles = r.map((x) => x.title);
    ok(!titles.includes('Apple device (nearby info)') && !titles.includes('AirPods Pro') && !titles.includes('Windows PC') && !titles.includes('Unknown device')
       && !titles.includes('Samsung device'), W + 'the filter hides rotating and unnamed: ' + titles);
    ok(titles.includes('Tile') && titles.includes('ATC_5A210F') && titles.includes('AirTag / Find My') && titles.filter((t) => t === 'iBeacon').length === 2,
      W + 'the filter keeps the rest: ' + titles);
    ok(/\(5 hidden\)/.test(await p.evaluate(() => document.querySelector('#sheet .help').textContent)), W + 'the status says how many are hidden');
    await p.screenshot({path: cfg.shots + '/' + vw[2] + '-find-nearby-filtered.png'});
    await p.evaluate(() => { document.querySelector('.learn-filter input').click(); });   // off again (S.learnFilter)
    await wait(200);
    // Add on a rotating one: the warning first
    await p.evaluate(() => { const row = Array.from(document.querySelectorAll('.learn-list .item.bt-row')).find((x) => x.querySelector('.t').textContent === 'AirPods Pro');
      Array.from(row.querySelectorAll('button')).find((b) => /Add/.test(b.textContent)).click(); });
    await wait(400);
    const warnTxt = await p.evaluate(() => document.querySelector('#sheet').textContent);
    ok(/Its address rotates/.test(warnTxt) && /Add a phone/.test(warnTxt) && /Add anyway/.test(warnTxt), W + 'the rotating warning: ' + warnTxt.slice(0, 200));
    await p.screenshot({path: cfg.shots + '/' + vw[2] + '-find-nearby-rotating.png'});
    await p.evaluate(() => Array.from(document.querySelectorAll('#sheet button')).find((b) => b.textContent.trim() === 'Add anyway').click());
    await wait(400);
    let nm = await p.evaluate(() => { const i = document.querySelector('#sheet [data-key="name"]'); return i ? i.value : null; });
    ok(nm === 'AirPods Pro', W + 'the default name after the warning: ' + nm);
    // Add on a named device: its name as the default
    await openLearn(p, 'blepresence', 'Find nearby');
    await p.evaluate(() => { const row = Array.from(document.querySelectorAll('.learn-list .item.bt-row')).find((x) => x.querySelector('.t').textContent === 'Desk Keys');
      Array.from(row.querySelectorAll('button')).find((b) => /Add/.test(b.textContent)).click(); });
    await wait(400);
    nm = await p.evaluate(() => ({ name: (document.querySelector('#sheet [data-key="name"]') || {}).value, mac: (document.querySelector('#sheet [data-key="mac"]') || {}).value }));
    ok(nm.name === 'Desk Keys' && nm.mac === 'D1:6E:42:0B:93:C8', W + 'Add takes the name and the MAC: ' + JSON.stringify(nm));
    // an unnamed one: no made-up name
    await openLearn(p, 'blepresence', 'Find nearby');
    await p.evaluate(() => { const row = Array.from(document.querySelectorAll('.learn-list .item.bt-row')).find((x) => x.querySelector('.t').textContent === 'Unknown device');
      Array.from(row.querySelectorAll('button')).find((b) => /Add/.test(b.textContent)).click(); });
    await wait(400);
    nm = await p.evaluate(() => (document.querySelector('#sheet [data-key="name"]') || {}).value);
    ok(nm === '', W + 'an unnamed device gets no default name: ' + nm);
    // ---- Find sensors
    await openLearn(p, 'blesense', 'Find sensors');
    r = await p.evaluate(rows);
    ok(r.length === 5, W + 'five sensors: ' + r.length);
    const atc2 = r.find((x) => /^ATC_B7023D/.test(x.title)) || {};
    ok(atc2.chips.includes('Xiaomi') && /19\.8 °C/.test(atc2.vals) && /c-sensor/.test(atc2.icon), W + 'a named sensor: ' + JSON.stringify(atc2));
    const bth = r.find((x) => /^BTHome/.test(x.title)) || {};
    ok(bth.chips.includes('Shelly'), W + 'BTHome by Shelly: ' + JSON.stringify(bth));
    await p.screenshot({path: cfg.shots + '/' + vw[2] + '-find-sensors.png'});
    ok(!errors.length, W + 'page errors: ' + errors.join(' | '));
    await ctx.close();
  }
  await b.close();
  console.log(JSON.stringify(out));
})().catch((e) => { out.bad.push('crashed: ' + String(e).slice(0, 400)); console.log(JSON.stringify(out)); });
