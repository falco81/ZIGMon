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
    const wide = await p.evaluate(() => document.documentElement.scrollWidth - window.innerWidth);
    ok(wide <= 0, W + 'nothing wider than the window: ' + wide);
    ok(!errors.length, W + 'page errors: ' + errors.join(' | '));
    await ctx.close();
  }
  await b.close();
  console.log(JSON.stringify(out));
})().catch((e) => { out.bad.push('script: ' + String(e).slice(0, 500)); console.log(JSON.stringify(out)); });
