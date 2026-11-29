// The page half of test/review563_ble_known_ui.py: the gateway's BLE lists say what ZIGMon already has by another
// route (PROTOCOL.md 11.11) - Find sensors, Find nearby, the sensor and tag cards - at a desktop's width and a
// phone's, with screenshots into cfg.shots. Prints one JSON line: {bad: [...], said: [...], checked: n}.
const { chromium } = require('playwright');
const fs = require('fs');
const cfg = JSON.parse(process.env.H_CFG);
const out = {bad: [], said: [], checked: 0};
const ok = (cond, what) => { out.checked++; if (!cond) out.bad.push(what); return cond; };
const wait = (ms) => new Promise((r) => setTimeout(r, ms));
fs.mkdirSync(cfg.shots, {recursive: true});

const rows = () => Array.from(document.querySelectorAll('.learn-list .item.bt-row')).map((r) => ({
  title: (r.querySelector('.t') || {}).textContent || '',
  mac: ((r.querySelector('.bt-main > .s .mono') || {}).textContent || '').trim(),
  zk: (r.querySelector('.zk') || {}).textContent || '',
  zkCls: (r.querySelector('.zk') || {}).className || '',
  chip: (r.querySelector('.zk .chip') || {}).textContent || '',
  buttons: Array.from(r.querySelectorAll('button')).map((b) => b.textContent.trim()),
  primary: Array.from(r.querySelectorAll('button.primary')).map((b) => b.textContent.trim()),
  badge: (r.querySelector('.bt-side .badge') || {}).textContent || '',
}));

async function openLearn(p, mod, button) {
  await p.goto(cfg.base + '/#/m/' + mod);
  await p.waitForFunction((t) => Array.from(document.querySelectorAll('button')).some((b) => b.textContent.trim() === t), button, {timeout: 15000});
  await p.evaluate((t) => Array.from(document.querySelectorAll('button')).find((b) => b.textContent.trim() === t).click(), button);
  await p.waitForFunction(() => /found( \(\d+ hidden\))?\./.test((document.querySelector('#sheet .help') || {}).textContent || ''), null, {timeout: 20000});
  await wait(300);
}
const wide = () => ({ over: document.documentElement.scrollWidth > innerWidth + 1,
  list: (() => { const l = document.querySelector('.learn-list'); return !!l && l.scrollWidth > l.clientWidth + 1; })() });

(async () => {
  const b = await chromium.launch();
  for (const vw of [[1440, 1000, 'desktop'], [390, 860, 'phone']]) {
    const ctx = await b.newContext({viewport: {width: vw[0], height: vw[1]}, colorScheme: 'dark'});
    const p = await ctx.newPage();
    const errors = [];
    p.on('pageerror', (e) => errors.push(String(e).slice(0, 300)));
    p.on('console', (m) => { if (m.type() === 'error') errors.push(m.text().slice(0, 300)); });
    const W = vw[2] + ': ';
    const byMac = (r, m) => r.find((x) => x.mac === m) || {};

    // ---- Find sensors: the Zigbee twin, one added on another gateway, a stranger, one added here
    await openLearn(p, 'blesense', 'Find sensors');
    let r = await p.evaluate(rows);
    const twin = byMac(r, 'C0:2C:ED:21:26:A8');
    ok(/Already in ZIGMon as Temp-Obyvak \(Zigbee\)/.test(twin.zk) && /its Bluetooth is still on/.test(twin.zk), W + 'the Zigbee twin says so: ' + JSON.stringify(twin));
    ok(/Switch Bluetooth off on the device \(Shelly app \/ device settings\)/.test(twin.zk) && /battery/.test(twin.zk) && /SBHT-203C/.test(twin.zk),
      W + 'the twin\'s hint: ' + twin.zk);
    ok(/warn/.test(twin.zkCls) && twin.chip === 'in ZIGMon', W + 'the twin\'s chip: ' + twin.chip + ' ' + twin.zkCls);
    ok(twin.buttons.includes('Add anyway') && !twin.primary.length, W + 'the twin\'s Add is "Add anyway", not primary: ' + JSON.stringify(twin.buttons));
    const other = byMac(r, 'A4:C1:38:77:10:4E');
    ok(/Already added on Attic gateway as Bedroom/.test(other.zk) && /second copy/.test(other.zk) && other.chip === 'on Attic gateway' && /info/.test(other.zkCls),
      W + 'a sensor added on another gateway: ' + JSON.stringify(other));
    ok(other.buttons.includes('Add anyway'), W + 'its Add: ' + other.buttons);
    const stranger = byMac(r, 'A4:C1:38:B7:02:3D');
    ok(stranger.title && !stranger.zk && stranger.primary.includes('Add'), W + 'a stranger is as before: ' + JSON.stringify(stranger));
    const here = byMac(r, 'A4:C1:38:5A:21:0F');
    ok(/added: Living room/.test(here.badge) && !here.zk, W + 'one added here: ' + JSON.stringify(here));
    let st = await p.evaluate(wide);
    ok(!st.over && !st.list, W + 'Find sensors wider than the window: ' + JSON.stringify(st));
    await p.evaluate(() => { const l = document.querySelector('#sheet .panel'); const z = document.querySelector('.learn-list .zk'); if (z) z.scrollIntoView({block: 'center'}); });
    await wait(150);
    await p.screenshot({path: cfg.shots + '/' + vw[2] + '-find-sensors.png'});
    // Add anyway asks first, then the form with its name and MAC
    await p.evaluate(() => { const row = Array.from(document.querySelectorAll('.learn-list .item.bt-row')).find((x) => /C0:2C:ED:21:26:A8/.test(x.textContent));
      Array.from(row.querySelectorAll('button')).find((x) => x.textContent.trim() === 'Add anyway').click(); });
    await wait(400);
    const ask = await p.evaluate(() => document.querySelector('#sheet').textContent);
    ok(/Already in ZIGMon as Temp-Obyvak/.test(ask) && /Add it here anyway\?/.test(ask), W + 'Add anyway asks: ' + ask.slice(0, 240));
    await p.screenshot({path: cfg.shots + '/' + vw[2] + '-add-anyway.png'});
    await p.evaluate(() => Array.from(document.querySelectorAll('#sheet button')).find((x) => x.textContent.trim() === 'Add anyway').click());
    await wait(400);
    const form = await p.evaluate(() => ({ name: (document.querySelector('#sheet [data-key="name"]') || {}).value, mac: (document.querySelector('#sheet [data-key="mac"]') || {}).value }));
    ok(form.mac === 'C0:2C:ED:21:26:A8' && form.name === 'BLU H&T 26A8', W + 'then the form: ' + JSON.stringify(form));
    // Cancel there: nothing added
    await p.evaluate(() => Array.from(document.querySelectorAll('#sheet button')).find((x) => x.textContent.trim() === 'Cancel').click());
    await wait(200);

    // ---- the sensor cards: the one added here that is also a Zigbee device
    await p.goto(cfg.base + '/#/m/blesense');
    await p.waitForFunction(() => document.querySelectorAll('.sensor-card').length > 0, null, {timeout: 15000});
    const cards = await p.evaluate(() => Array.from(document.querySelectorAll('.sensor-card')).map((c) => ({ name: c.querySelector('.ent-name').textContent, zk: (c.querySelector('.zk') || {}).textContent || '' })));
    const kids = cards.find((c) => c.name === 'Kids room') || {};
    ok(/Also in ZIGMon as Kids-Temp \(Zigbee\)/.test(kids.zk) && /still on/.test(kids.zk), W + 'the card of a sensor that is also Zigbee: ' + JSON.stringify(kids));
    ok(cards.filter((c) => c.zk).length === 1, W + 'only that card says so: ' + JSON.stringify(cards.map((c) => c.name + ':' + !!c.zk)));
    st = await p.evaluate(wide);
    ok(!st.over, W + 'the sensors page wider than the window');
    await p.evaluate(() => { const z = document.querySelector('.sensor-card .zk'); if (z) z.scrollIntoView({block: 'center'}); });
    await wait(150);
    await p.screenshot({path: cfg.shots + '/' + vw[2] + '-sensor-cards.png'});

    // ---- Find nearby: the Zigbee button, a Shelly Wi-Fi plug (+2) and a Shelly Pro (+3: probably), the gateway, a tag
    // added on another gateway, strangers
    await openLearn(p, 'blepresence', 'Find nearby');
    r = await p.evaluate(rows);
    const btn = byMac(r, 'C0:2C:ED:33:01:B4');
    ok(/Already in ZIGMon as Button-Hall \(Zigbee\)/.test(btn.zk) && btn.buttons.includes('Add anyway'), W + 'the Zigbee button: ' + JSON.stringify(btn));
    const plug = byMac(r, '3C:61:05:A1:B2:12');
    ok(/Already in ZIGMon as Kitchen plug \(Shelly Wi-Fi\)/.test(plug.zk) && /still on/.test(plug.zk) && /Settings → Bluetooth/.test(plug.zk)
       && !/probably/i.test(plug.zk), W + 'the Shelly plug (Wi-Fi + 2): ' + JSON.stringify(plug));
    const pro = byMac(r, 'E8:6B:EA:30:41:0B');
    ok(/Probably in ZIGMon as Boiler relay \(Shelly Wi-Fi\)/.test(pro.zk) && /probably still on/.test(pro.zk) && pro.chip === 'probably in ZIGMon',
      W + 'the Shelly Pro (Wi-Fi + 3): probably: ' + JSON.stringify(pro));
    const gw = byMac(r, 'F4:12:FA:0A:1B:22');
    ok(/This is the gateway Attic gateway/.test(gw.zk) && !gw.buttons.some((x) => /Add/.test(x)) && /gateway/.test(gw.badge), W + 'the gateway: no Add: ' + JSON.stringify(gw));
    const pc = byMac(r, '5A:30:C4:88:12:6F');
    ok(pc.title === 'Windows PC' && !pc.zk, W + 'a stranger: ' + JSON.stringify(pc));
    const tile = byMac(r, 'C8:FD:19:4A:0B:77');
    ok(/added: Car keys/.test(tile.badge) && !tile.zk, W + 'a tag added here (and on another gateway): the "added" badge: ' + JSON.stringify(tile));
    st = await p.evaluate(wide);
    ok(!st.over && !st.list, W + 'Find nearby wider than the window: ' + JSON.stringify(st));
    await p.screenshot({path: cfg.shots + '/' + vw[2] + '-find-nearby.png'});
    await p.evaluate(() => { const z = Array.from(document.querySelectorAll('.learn-list .zk'))[2]; if (z) z.scrollIntoView({block: 'center'}); });
    await wait(150);
    await p.screenshot({path: cfg.shots + '/' + vw[2] + '-find-nearby-known.png'});
    // the filter keeps every row ZIGMon has
    await p.evaluate(() => document.querySelector('.learn-filter input').click());
    await wait(200);
    r = await p.evaluate(rows);
    ok(['C0:2C:ED:33:01:B4', '3C:61:05:A1:B2:12', 'E8:6B:EA:30:41:0B', 'F4:12:FA:0A:1B:22'].every((m) => r.some((x) => x.mac === m)), W + 'the filter keeps ZIGMon\'s: ' + r.map((x) => x.mac));
    await p.evaluate(() => document.querySelector('.learn-filter input').click());
    await wait(150);

    // ---- the tag cards: Car keys is added on the Attic gateway too
    await p.goto(cfg.base + '/#/m/blepresence');
    await p.waitForFunction(() => document.querySelectorAll('.tag-card').length > 0, null, {timeout: 15000});
    const tags = await p.evaluate(() => Array.from(document.querySelectorAll('.tag-card')).map((c) => ({ name: c.querySelector('.ent-name').textContent, zk: (c.querySelector('.zk') || {}).textContent || '' })));
    const keys = tags.find((c) => c.name === 'Car keys') || {};
    ok(/Also added on Attic gateway as Car keys/.test(keys.zk) && /room to room/.test(keys.zk), W + 'the tag card: ' + JSON.stringify(keys));
    await p.screenshot({path: cfg.shots + '/' + vw[2] + '-tag-cards.png'});
    ok(!errors.length, W + 'page errors: ' + errors.join(' | '));
    await ctx.close();
  }
  await b.close();
  console.log(JSON.stringify(out));
})().catch((e) => { out.bad.push('crashed: ' + String(e).slice(0, 400)); console.log(JSON.stringify(out)); });
