// The page half of test/esp32_tuyalock_ui.py: the Tuya locks module's page (firmware 1.4.0) as the gateway serves
// it - a lock's card, Add lock -> Scan -> a picked lock fills in its uuid, the "Opens with" choice - at a desktop's
// width and a phone's, screenshots into cfg.shots. Prints one JSON line: {bad: [...], said: [...], checked: n}.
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

(async () => {
  const b = await chromium.launch();
  for (const vw of [[1440, 1000, 'desktop'], [390, 860, 'phone']]) {
    const ctx = await b.newContext({viewport: {width: vw[0], height: vw[1]}, colorScheme: 'dark'});
    const p = await ctx.newPage();
    const errors = [];
    p.on('pageerror', (e) => errors.push(String(e).slice(0, 300)));
    p.on('console', (m) => { if (m.type() === 'error') errors.push(m.text().slice(0, 300)); });
    const W = vw[2] + ': ';
    await p.goto(cfg.base + '/#/m/tuyalock');
    await p.waitForFunction(() => /Bedroom box/.test(document.body.textContent), null, {timeout: 15000});
    await wait(400);
    const body = await p.evaluate(() => document.body.textContent);
    ok(/Tuya locks/.test(body), W + 'the page names the module');
    ok(/Bedroom box/.test(body) && /tuyafake0001box/.test(body), W + 'the lock\'s card with its uuid');
    ok(/dc:23:4f:0a:1b:2c/.test(body), W + '(1.5.7) the lock\'s card with its Bluetooth address');
    ok(!/9f\b.*9f|local_key.*[0-9a-f]{16}/.test(body), W + 'no key on the page beyond its last two characters');
    await p.screenshot({path: cfg.shots + '/tuyalock-' + vw[2] + '.png', fullPage: true});
    ok(await click(p, 'Add lock'), W + 'Add lock');
    await p.waitForFunction(() => document.querySelector('#sheet form'), null, {timeout: 5000});
    const opts = await p.evaluate(() => Array.from(document.querySelectorAll('#sheet select option')).map((o) => o.value));
    ok(['auto', 'unlock_check', 'automatic_lock', 'custom'].every((v) => opts.includes(v)), W + 'Opens with: ' + opts);
    ok(await click(p, 'Scan'), W + 'the Scan tab');
    await wait(200);
    ok(await click(p, 'Scan for locks'), W + 'Scan for locks');
    await p.waitForFunction(() => /tuyafake0002new/.test((document.querySelector('#sheet') || {}).textContent || ''), null, {timeout: 8000});
    const rows = await p.evaluate(() => Array.from(document.querySelectorAll('#sheet .list .item')).map((r) => r.textContent));
    ok(rows.length === 2 && /added: Bedroom box/.test(rows[0]) && /protocol 3/.test(rows[1]), W + 'the scan: ' + JSON.stringify(rows));
    await p.screenshot({path: cfg.shots + '/tuyalock-scan-' + vw[2] + '.png'});
    await p.evaluate(() => Array.from(document.querySelectorAll('#sheet .list .item.pick')).find((r) => /tuyafake0002new/.test(r.textContent)).click());
    await wait(300);
    const uuid = await p.evaluate(() => (document.querySelector('#sheet input[data-key="uuid"]') || {}).value);
    ok(uuid === 'tuyafake0002new', W + 'picking a scanned lock fills in its uuid: ' + JSON.stringify(uuid));
    await p.screenshot({path: cfg.shots + '/tuyalock-add-' + vw[2] + '.png', fullPage: true});
    // (1.4.1) the imports: the Tuya cloud project, a key file
    ok(await click(p, 'Tuya cloud'), W + 'the Tuya cloud tab');
    await wait(200);
    const cf = await p.evaluate(() => ['region', 'access_id', 'access_secret'].map((k) => {
      const e = document.querySelector('#sheet [data-key="' + k + '"]');
      return e ? e.tagName + ':' + (e.type || '') : null;
    }));
    ok(cf[0] === 'SELECT:select-one' && cf[1] === 'INPUT:text' && cf[2] === 'INPUT:password', W + 'the cloud form: ' + cf);
    ok(/iot\.tuya\.com/.test(await p.evaluate(() => document.querySelector('#sheet').textContent)) &&
       /QR code/.test(await p.evaluate(() => document.querySelector('#sheet').textContent)), W + 'the cloud form says how (iot.tuya.com, the QR code)');
    const fill = (k, v) => p.evaluate(([k, v]) => { document.querySelector('#sheet [data-key="' + k + '"]').value = v; }, [k, v]);
    await fill('access_id', 'fakeaccessid0000');
    await fill('access_secret', 'wrongsecret00000000');
    ok(await click(p, 'Fetch my locks'), W + 'Fetch my locks');
    await p.waitForFunction(() => /sign invalid/.test(document.body.textContent), null, {timeout: 5000}).catch(() => {});
    ok(/sign invalid/.test(await p.evaluate(() => document.body.textContent)), W + 'a wrong secret says what the cloud said');
    ok(await p.evaluate(() => document.querySelector('#sheet [data-key="access_secret"]').value) === '', W + 'the secret is cleared after a fetch');
    await fill('access_secret', 'fakesecret0000000000000000000000');
    await click(p, 'Fetch my locks');
    await p.waitForFunction(() => /Kitchen drawer/.test((document.querySelector('#sheet') || {}).textContent || ''), null, {timeout: 5000});
    const picks = await p.evaluate(() => Array.from(document.querySelectorAll('#sheet .list label.item')).map((r) => {
      const cb = r.querySelector('input[type=checkbox]');
      return {t: r.textContent, on: cb.checked, off: cb.disabled};
    }));
    ok(picks.length === 3 && /Kitchen drawer/.test(picks[0].t) && picks[0].on && !picks[0].off, W + 'a lock with its keys is ticked: ' + JSON.stringify(picks[0]));
    ok(picks.length === 3 && /Office cabinet/.test(picks[1].t) && picks[1].off && /no uuid/.test(picks[1].t), W + 'a lock without a uuid can not be ticked, and says why');
    ok(picks.length === 3 && /Desk plug/.test(picks[2].t) && !picks[2].on && !picks[2].off, W + 'a device that is not a lock comes last, not ticked');
    const sheet = await p.evaluate(() => document.querySelector('#sheet').textContent);
    ok(!/fakecloudkey/.test(sheet) && !/bf00fakecloud/.test(sheet), W + 'no key and no device id on the page');
    await p.screenshot({path: cfg.shots + '/tuyalock-cloud-' + vw[2] + '.png'});
    ok(await click(p, 'Add selected'), W + 'Add selected');
    await wait(500);
    let posts = (await (await p.request.get(cfg.base + '/api/test/tuya_posts')).json()).posts;
    const imp = posts.filter((x) => x.call === 'cloud_import').pop();
    ok(imp && imp.body.sns.length === 1 && /^\d+\.0$/.test(imp.body.sns[0]), W + 'the import names the pick, not the device: ' + JSON.stringify(imp && imp.body));

    ok(await click(p, 'Add lock'), W + 'Add lock again');
    await p.waitForFunction(() => document.querySelector('#sheet form'), null, {timeout: 5000});
    ok(await click(p, 'Key file'), W + 'the Key file tab');
    await wait(200);
    ok(await p.evaluate(() => !!document.querySelector('#sheet input[type=file]') && !!document.querySelector('#sheet textarea')), W + 'a file picker and a paste box');
    // (1.4.2) no bare browser file button: a drop zone styled like the page's, which names the file once it is read
    ok(await p.evaluate(() => { const i = document.querySelector('#sheet input[type=file]'); const z = document.querySelector('#sheet .kf-drop');
      return !!z && i.hidden && i.offsetWidth === 0 && z.contains(i) && /Drop the key file here/.test(z.textContent); }), W + 'a styled drop zone, no bare file button');
    await p.setInputFiles('#sheet input[type=file]', {name: 'devices.json', mimeType: 'application/json', buffer: Buffer.from('[{"name":"Picked","id":"bf00fakefile0009","key":"fakefilekey00009","uuid":"tuyafakefile009","category":"ms"}]')});
    await p.waitForFunction(() => /devices\.json/.test((document.querySelector('#sheet .kf-drop') || {}).textContent || ''), null, {timeout: 5000}).catch(() => {});
    ok(await p.evaluate(() => { const z = document.querySelector('#sheet .kf-drop'); return z.classList.contains('has') && /devices\.json/.test(z.textContent) && /Picked/.test(document.querySelector('#sheet textarea').value); }),
       W + 'a chosen file is named in the zone and read into the box');
    await p.screenshot({path: cfg.shots + '/tuyalock-filepicked-' + vw[2] + '.png'});
    await p.evaluate(() => { const t = document.querySelector('#sheet textarea'); t.value = ''; t.dispatchEvent(new Event('input')); });
    ok(await p.evaluate(() => !document.querySelector('#sheet .kf-drop').classList.contains('has')), W + 'editing the box forgets the file name');
    const devicesJson = JSON.stringify([
      {name: 'Garage box', id: 'bf00fakefile0001', key: 'fakefilekey00001', mac: 'aa:bb', uuid: 'tuyafakefile001', category: 'ms', product_id: 'p',
       icon: 'https://x/y.png', mapping: {'1': {code: 'x'}}, ip: '10.0.0.9', version: '3.3'},
      {name: 'Lamp', id: 'bf00fakefile0002', key: 'fakefilekey00002', category: 'dj'},
      {result: {devices: [{name: 'Shed lock', id: 'bf00fakefile0003', local_key: 'fakefilekey00003', uuid: 'tuyafakefile003', category: 'jtmspro', mac: 'DC234F0A1B2C', secKey: 'SECKEYfake012345', status: [{code: 'ble_unlock_check', value: 'AAH//zEyMzQ1Njc4Ad6tvu8AAA=='}, {code: 'residual_electricity', value: 90}]}]}}]);
    await p.evaluate((t) => { document.querySelector('#sheet textarea').value = t; }, devicesJson);
    ok(await click(p, 'Read the file'), W + 'Read the file');
    await p.waitForFunction(() => /Shed lock/.test((document.querySelector('#sheet') || {}).textContent || ''), null, {timeout: 5000});
    posts = (await (await p.request.get(cfg.base + '/api/test/tuya_posts')).json()).posts;
    const kf = posts.filter((x) => x.call === 'keys').pop();
    const keysSent = kf ? kf.body.devices.map((d) => Object.keys(d).sort().join(',')) : [];
    const shed = kf ? kf.body.devices.find((d) => d.name === 'Shed lock') : null;
    ok(kf && kf.body.devices.length === 3 && keysSent.every((k) => k === 'category,id,local_key,name,uuid' || k === 'category,id,local_key,mac,name,uuid' || k === 'ble_unlock_check,category,id,local_key,mac,name,sec_key,uuid'),
       W + 'only name, id, local_key, uuid, category and a Bluetooth address go to the gateway: ' + JSON.stringify(keysSent));
    ok(shed && shed.mac === 'DC234F0A1B2C', W + '(1.5.7) a lock\'s Bluetooth address from the file goes on: ' + JSON.stringify(shed));
    ok(shed && shed.ble_unlock_check === 'AAH//zEyMzQ1Njc4Ad6tvu8AAA==' && !('status' in shed), W + '(1.5.8) a lock\'s unlock check from its status goes on, nothing else of the status');
    ok(kf && kf.body.devices.filter((d) => d.ble_unlock_check).length === 1, W + '(1.5.8) only the lock with a check carries one');
    ok(shed && shed.sec_key === 'SECKEYfake012345' && kf.body.devices.filter((d) => d.sec_key).length === 1, W + '(1.5.9) a lock\'s Security V2 key (secKey) goes on as sec_key');
    ok(kf && !JSON.stringify(kf.body).includes('10.0.0.9') && !JSON.stringify(kf.body).includes('aa:bb'), W + 'no IP address, and no broken MAC, from the file goes on');
    const fileRows = await p.evaluate(() => Array.from(document.querySelectorAll('#sheet .list label.item')).map((r) => r.textContent));
    ok(fileRows.length === 3 && /Garage box/.test(fileRows[0]) && /Shed lock/.test(fileRows[1]) && /Lamp/.test(fileRows[2]), W + 'the file\'s locks first: ' + JSON.stringify(fileRows));
    await p.screenshot({path: cfg.shots + '/tuyalock-file-' + vw[2] + '.png'});
    ok(await click(p, 'Cancel'), W + 'Cancel the file import');
    await wait(300);
    ok(await click(p, 'Add lock'), W + 'Add lock a third time');
    await p.waitForFunction(() => document.querySelector('#sheet form'), null, {timeout: 5000});
    await click(p, 'Key file');
    await wait(200);
    await p.evaluate(() => { document.querySelector('#sheet textarea').value = 'not json {'; });
    await click(p, 'Read the file');
    await p.waitForFunction(() => /not JSON/.test(document.body.textContent), null, {timeout: 5000}).catch(() => {});
    ok(/not JSON/.test(await p.evaluate(() => document.body.textContent)), W + 'a file that is not JSON says so');
    ok(await p.evaluate(() => document.querySelector('#sheet textarea').value) === '', W + 'the pasted file is cleared from the page');
    await click(p, 'Cancel');
    await wait(300);

    const wide = await p.evaluate(() => document.documentElement.scrollWidth - window.innerWidth);
    ok(wide <= 0, W + 'nothing wider than the window: ' + wide);
    ok(!errors.length, W + 'page errors: ' + errors.join(' | '));
    await ctx.close();
  }
  await b.close();
  console.log(JSON.stringify(out));
})().catch((e) => { out.bad.push('script: ' + String(e).slice(0, 500)); console.log(JSON.stringify(out)); process.exit(0); });
