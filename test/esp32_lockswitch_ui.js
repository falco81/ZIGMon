// The page half of test/esp32_lockswitch_ui.py: a lock's own on/off switch on the Yeelock and Tuya lock cards, and the
// Yeelock key file in the Add sheet's Key file tab (the Tuya one's component) - at a desktop's width and a phone's,
// screenshots into cfg.shots. Prints one JSON line: {bad: [...], said: [...], checked: n}.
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
const posts = async (p) => (await (await p.request.get(cfg.base + '/api/test/lock_posts')).json()).posts;
// every card of the page: its name, whether it is greyed, its switch, its buttons
const cards = (p) => p.evaluate(() => Array.from(document.querySelectorAll('.card.ent')).map((c) => ({
  name: (c.querySelector('.ent-name') || {}).textContent,
  off: c.classList.contains('item-off'),
  sw: !!c.querySelector('input.toggle.item-switch'),
  on: (c.querySelector('input.toggle.item-switch') || {}).checked,
  text: c.textContent,
  badges: Array.from(c.querySelectorAll('.ent-head .badge, .ent-head [class*=badge]')).map((x) => x.textContent.trim()),
  buttons: Array.from(c.querySelectorAll('button')).map((b) => b.textContent.trim()),
})));

(async () => {
  const b = await chromium.launch();
  for (const vw of [[1440, 1000, 'desktop'], [390, 860, 'phone']]) {
    const ctx = await b.newContext({viewport: {width: vw[0], height: vw[1]}, colorScheme: 'dark'});
    const p = await ctx.newPage();
    const errors = [];
    p.on('pageerror', (e) => errors.push(String(e).slice(0, 300)));
    p.on('console', (m) => { if (m.type() === 'error') errors.push(m.text().slice(0, 300)); });
    const W = vw[2] + ': ';

    // ---- the Yeelock page: three locks on, one switched off
    await p.goto(cfg.base + '/#/m/yeelock');
    await p.waitForFunction(() => /Shed padlock/.test(document.body.textContent), null, {timeout: 15000});
    await wait(400);
    let cs = await cards(p);
    const shed = cs.find((c) => c.name === 'Shed padlock'), front = cs.find((c) => c.name === 'Front drawer');
    ok(cs.length === 4, W + 'four lock cards: ' + cs.map((c) => c.name));
    ok(front && front.sw && front.on && !front.off, W + 'a lock that is on: its switch on, not greyed');
    ok(cs.filter((c) => c.name !== 'Shed padlock').every((c) => c.sw && c.on), W + 'every lock that is on has its switch, on');
    ok(front && ['Open', 'Unlock', 'Lock', 'Refresh', 'Check', 'Edit', 'Delete'].every((x) => front.buttons.includes(x)),
       W + 'a lock that is on keeps its actions: ' + (front && front.buttons));
    ok(shed && shed.off && shed.sw && shed.on === false, W + 'the lock switched off: greyed, its switch off');
    ok(shed && shed.badges.includes('Off') && /does not see it/.test(shed.text), W + 'it says Off, and what that means: ' + JSON.stringify(shed && shed.badges));
    ok(shed && !['Open', 'Unlock', 'Lock', 'Refresh', 'Check'].some((x) => shed.buttons.includes(x)) && shed.buttons.includes('Edit') && shed.buttons.includes('Delete'),
       W + 'no actions and no Check on it, Edit and Delete kept: ' + (shed && shed.buttons));
    ok(shed && /TEST0009/.test(shed.text) && !/5d5d|[0-9a-f]{16}/.test(shed.text), W + 'its serial number, never its key');
    // the switch is the page's switch: the same look as the module's own switch
    const look = await p.evaluate(() => {
      const a = document.querySelector('input.toggle.item-switch'), m = document.querySelector('.mod-switch input.toggle');
      if (!a || !m) return null;
      const sa = getComputedStyle(a), sm = getComputedStyle(m);
      return [sa.width === sm.width, sa.height === sm.height, sa.borderRadius === sm.borderRadius, a.getBoundingClientRect().width > 20];
    });
    ok(look && look.every(Boolean), W + 'the card\'s switch looks like the module\'s switch: ' + JSON.stringify(look));
    await p.screenshot({path: cfg.shots + '/lockswitch-yeelock-' + vw[2] + '.png', fullPage: true});

    // switch the shed padlock on, then the front drawer off
    await p.evaluate(() => { const c = Array.from(document.querySelectorAll('.card.ent')).find((x) => /Shed padlock/.test(x.textContent)); c.querySelector('input.item-switch').click(); });
    await p.waitForFunction(() => { const c = Array.from(document.querySelectorAll('.card.ent')).find((x) => /Shed padlock/.test(x.textContent)); return c && !c.classList.contains('item-off'); }, null, {timeout: 5000}).catch(() => {});
    let ps = await posts(p);
    let last = ps.filter((x) => x.module === 'yeelock' && x.call === 'enable').pop();
    ok(last && last.body.id === 'shed' && last.body.enabled === true && Object.keys(last.body).length === 2, W + 'switching it on posts {id, enabled: true}: ' + JSON.stringify(last && last.body));
    cs = await cards(p);
    const shedOn = cs.find((c) => c.name === 'Shed padlock');
    ok(shedOn && !shedOn.off && shedOn.on, W + 'switched on: its card is a lock again');
    await p.evaluate(() => { const c = Array.from(document.querySelectorAll('.card.ent')).find((x) => /Front drawer/.test(x.textContent)); c.querySelector('input.item-switch').click(); });
    await p.waitForFunction(() => { const c = Array.from(document.querySelectorAll('.card.ent')).find((x) => /Front drawer/.test(x.textContent)); return c && c.classList.contains('item-off'); }, null, {timeout: 5000}).catch(() => {});
    ps = await posts(p);
    last = ps.filter((x) => x.module === 'yeelock' && x.call === 'enable').pop();
    ok(last && last.body.id === 'front' && last.body.enabled === false, W + 'switching one off posts enabled: false: ' + JSON.stringify(last && last.body));
    cs = await cards(p);
    ok((cs.find((c) => c.name === 'Front drawer') || {}).off === true, W + 'switched off: its card greyed at once');

    // Edit carries the switch; saving it sends "enabled"
    await p.evaluate(() => { const c = Array.from(document.querySelectorAll('.card.ent')).find((x) => /Front drawer/.test(x.textContent));
      Array.from(c.querySelectorAll('button')).find((x) => x.textContent.trim() === 'Edit').click(); });
    await p.waitForFunction(() => document.querySelector('#sheet form'), null, {timeout: 5000});
    const ed = await p.evaluate(() => { const i = document.querySelector('#sheet input[data-key="enabled"]'); return i ? {type: i.type, on: i.checked, label: i.closest('label').textContent} : null; });
    ok(ed && ed.type === 'checkbox' && ed.on === false && /^On/.test(ed.label), W + 'Edit has the switch, off for a lock that is off: ' + JSON.stringify(ed));
    await p.evaluate(() => document.querySelector('#sheet input[data-key="enabled"]').click());
    ok(await click(p, 'Save'), W + 'Save');
    await wait(500);
    ps = await posts(p);
    last = ps.filter((x) => x.module === 'yeelock' && x.call === 'item').pop();
    ok(last && last.item === 'front' && last.body.enabled === true && !('key' in last.body), W + 'the edit sends enabled, no key left empty: ' + JSON.stringify(last && last.body));
    cs = await cards(p);
    ok((cs.find((c) => c.name === 'Front drawer') || {}).off === false, W + 'switched on in Edit: a lock again');

    // ---- the Yeelock Add sheet: the Tuya sheet's tabs, the same drop zone
    ok(await click(p, 'Add lock'), W + 'Add lock');
    await p.waitForFunction(() => document.querySelector('#sheet form'), null, {timeout: 5000});
    const tabs = await p.evaluate(() => Array.from(document.querySelectorAll('#sheet .tabs button')).map((x) => x.textContent));
    ok(JSON.stringify(tabs) === JSON.stringify(['By hand', 'Scan', 'Yeelock account', 'Key file']), W + 'the tabs, as the Tuya locks\': ' + JSON.stringify(tabs));
    ok(await p.evaluate(() => (document.querySelector('#sheet input[data-key="enabled"]') || {}).checked === true), W + 'a new lock starts switched on');
    ok(await click(p, 'Yeelock account'), W + 'the account tab');
    await wait(200);
    const af = await p.evaluate(() => ['zone', 'username', 'password'].map((k) => { const e = document.querySelector('#sheet [data-key="' + k + '"]'); return e ? e.type : null; }));
    ok(af.join() === 'text,text,password', W + 'the account form as before: ' + af);
    ok(await p.evaluate(() => Array.from(document.querySelectorAll('#sheet button')).some((x) => x.textContent.trim() === 'Fetch my locks')), W + 'its button says Fetch my locks');
    ok(await click(p, 'Key file'), W + 'the Key file tab');
    await wait(200);
    ok(await p.evaluate(() => { const i = document.querySelector('#sheet input[type=file]'); const z = document.querySelector('#sheet .kf-drop');
      return !!z && !!i && i.hidden && z.contains(i) && /Drop the key file here/.test(z.textContent) && !!document.querySelector('#sheet textarea'); }),
       W + 'the same styled drop zone and paste box as the Tuya locks\'');
    ok(/yeelock_key_dump\.py/.test(await p.evaluate(() => document.querySelector('#sheet').textContent)), W + 'it says which utility makes the file');
    const keyFile = JSON.stringify([
      {name: 'Bedside table', sn: 'EL_TEST0004', sign_key: '00112233445566778899AABBCCDDEEFF', mac: 'aa:bb:cc:dd:ee:ff', extra: 'x'},
      {name: 'Front drawer', sn: 'TEST0001', sign_key: '0011223344556677'},
      {lock_name: 'Gate box', lock_sn: 'TEST0005', ble_sign_key: '00:11:22:33:44:55:66:77:88:99'}]);
    await p.setInputFiles('#sheet input[type=file]', {name: 'zigmon-yeelock-keys.json', mimeType: 'application/json', buffer: Buffer.from(keyFile)});
    await p.waitForFunction(() => /zigmon-yeelock-keys\.json/.test((document.querySelector('#sheet .kf-drop') || {}).textContent || ''), null, {timeout: 5000}).catch(() => {});
    ok(await p.evaluate(() => document.querySelector('#sheet .kf-drop').classList.contains('has')), W + 'the chosen file is named in the zone');
    await p.screenshot({path: cfg.shots + '/lockswitch-yeefile-' + vw[2] + '.png'});
    ok(await click(p, 'Read the file'), W + 'Read the file');
    await p.waitForFunction(() => /Gate box/.test((document.querySelector('#sheet') || {}).textContent || ''), null, {timeout: 5000}).catch(() => {});
    ps = await posts(p);
    const kf = ps.filter((x) => x.module === 'yeelock' && x.call === 'keys').pop();
    ok(kf && kf.body.devices.length === 3 && kf.body.devices.every((d) => Object.keys(d).sort().join() === 'name,sign_key,sn'),
       W + 'only name, sn and sign_key go to the gateway: ' + JSON.stringify(kf && kf.body.devices.map((d) => Object.keys(d))));
    ok(kf && kf.body.devices[0].sn === 'TEST0004' && kf.body.devices[0].sign_key === '00112233445566778899aabbccddeeff', W + 'EL_ dropped, the key as hex');
    ok(kf && kf.body.devices[2].name === 'Gate box' && kf.body.devices[2].sn === 'TEST0005' && kf.body.devices[2].sign_key === '00112233445566778899',
       W + 'the cloud\'s own lock list read too (lock_name, lock_sn, ble_sign_key)');
    ok(kf && !JSON.stringify(kf.body).includes('aa:bb:cc'), W + 'nothing else of the file goes on');
    const picks = await p.evaluate(() => Array.from(document.querySelectorAll('#sheet .list label.item')).map((r) => {
      const cb = r.querySelector('input[type=checkbox]');
      return {t: r.textContent, on: cb.checked};
    }));
    ok(picks.length === 3 && picks[0].on && /Bedside table/.test(picks[0].t), W + 'a new lock is ticked: ' + JSON.stringify(picks[0]));
    ok(picks.length === 3 && /Front drawer/.test(picks[1].t) && !picks[1].on && /added/.test(picks[1].t), W + 'one already added is not ticked (tick it to update its key)');
    ok(!/00112233|aabbccdd/i.test(await p.evaluate(() => document.querySelector('#sheet').textContent)), W + 'no sign key on the page');
    ok(await p.evaluate(() => document.querySelector('#sheet textarea') === null || document.querySelector('#sheet textarea').value === ''), W + 'the file is not kept in the page');
    await p.screenshot({path: cfg.shots + '/lockswitch-yeepick-' + vw[2] + '.png'});
    ok(await click(p, 'Add selected'), W + 'Add selected');
    await wait(500);
    ps = await posts(p);
    const imp = ps.filter((x) => x.module === 'yeelock' && x.call === 'cloud_import').pop();
    ok(imp && JSON.stringify(imp.body.sns) === JSON.stringify(['TEST0004', 'TEST0005']), W + 'the ticked ones are added by serial number: ' + JSON.stringify(imp && imp.body));

    // a file that is not right is refused, and says which lock - never its key
    for (const [bad, want] of [['not json {', /not JSON/], [JSON.stringify([{sn: 'TEST0004', sign_key: 'beefbeefbeefbe'}]), /Lock 1 in the file: sign key/],
      [JSON.stringify([{name: 'A', sn: 'TEST0004', sign_key: '0011223344556677'}, {name: 'B', sn: 'x y', sign_key: '0011223344556677'}]), /Lock 2 in the file: serial number/],
      [JSON.stringify({devices: []}), /Not a Yeelock key file/]]) {
      ok(await click(p, 'Add lock'), W + 'Add lock again');
      await p.waitForFunction(() => document.querySelector('#sheet form'), null, {timeout: 5000});
      await click(p, 'Key file');
      await wait(150);
      await p.evaluate((t) => { document.querySelector('#sheet textarea').value = t; }, bad);
      await click(p, 'Read the file');
      await p.waitForFunction((w) => new RegExp(w).test(document.body.textContent), want.source, {timeout: 4000}).catch(() => {});
      const said = await p.evaluate(() => document.body.textContent);
      ok(want.test(said), W + 'a wrong file is refused: ' + want);
      ok(!/beefbeefbeefbe|0011223344556677/.test(said), W + 'never with its key');
      ok(await p.evaluate(() => document.querySelector('#sheet textarea').value) === '', W + 'the pasted file is cleared');
      await click(p, 'Cancel');
      await wait(250);
    }

    // ---- the Tuya page: the same switch, the same off card
    await p.goto(cfg.base + '/#/m/tuyalock');
    await p.waitForFunction(() => /Attic chest/.test(document.body.textContent), null, {timeout: 15000});
    await wait(300);
    cs = await cards(p);
    const box = cs.find((c) => c.name === 'Bedroom box'), attic = cs.find((c) => c.name === 'Attic chest');
    ok(box && box.sw && box.on && !box.off && box.buttons.includes('Open'), W + 'the Tuya lock that is on: its switch on, its actions');
    ok(attic && attic.off && attic.sw && !attic.on && !attic.buttons.includes('Open') && !attic.buttons.includes('Check'), W + 'the Tuya lock switched off: greyed, no actions');
    await p.screenshot({path: cfg.shots + '/lockswitch-tuya-' + vw[2] + '.png', fullPage: true});
    await p.evaluate(() => { const c = Array.from(document.querySelectorAll('.card.ent')).find((x) => /Attic chest/.test(x.textContent)); c.querySelector('input.item-switch').click(); });
    await wait(600);
    ps = await posts(p);
    last = ps.filter((x) => x.module === 'tuyalock' && x.call === 'enable').pop();
    ok(last && last.body.id === 'attic' && last.body.enabled === true, W + 'the Tuya switch posts to /m/tuyalock/x/enable: ' + JSON.stringify(last && last.body));
    // put both pages back for the next width
    await p.request.post(cfg.base + '/api/m/tuyalock/x/enable', {data: {id: 'attic', enabled: false}});
    await p.request.post(cfg.base + '/api/m/yeelock/x/enable', {data: {id: 'shed', enabled: false}});

    const wide = await p.evaluate(() => document.documentElement.scrollWidth - window.innerWidth);
    ok(wide <= 0, W + 'nothing wider than the window: ' + wide);
    ok(!errors.length, W + 'page errors: ' + errors.join(' | '));
    await ctx.close();
  }
  await b.close();
  console.log(JSON.stringify(out));
})().catch((e) => { out.bad.push('script: ' + String(e).slice(0, 500)); console.log(JSON.stringify(out)); process.exit(0); });
