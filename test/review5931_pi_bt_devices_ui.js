// The page half of test/review5931_pi_bt_devices.py: the Raspberry Pi gateway's Audio page, its Bluetooth devices
// card - the paired speaker as a card (state pill, Connect now, Forget), Nearby (audio first, the paired one and the
// changing LE address left out under "Audio devices only", bars lit), Connect now turning the pill to Connected - at a
// desktop's width and a phone's. Prints one JSON line: {bad: [...], checked: n}.
const { chromium } = require('playwright');
const fs = require('fs');
const cfg = JSON.parse(process.env.H_CFG);
const out = { bad: [], checked: 0 };
const ok = (cond, what) => { out.checked++; if (!cond) out.bad.push(what); return cond; };
if (cfg.shots) fs.mkdirSync(cfg.shots, { recursive: true });
(async () => {
  const b = await chromium.launch();
  const errors = [];
  for (const [wd, ht, tag] of [[390, 844, 'phone'], [1440, 1000, 'desktop']]) {
    const cx = await b.newContext({ viewport: { width: wd, height: ht }, ignoreHTTPSErrors: true, colorScheme: 'dark', deviceScaleFactor: cfg.shots ? 2 : 1 });
    await cx.addCookies(cfg.cookies);
    const p = await cx.newPage();
    p.setDefaultTimeout(20000);
    p.on('pageerror', (e) => errors.push(tag + ': ' + String(e).slice(0, 300)));
    const shot = async (name) => { if (cfg.shots) await p.locator('.au-bt').screenshot({ path: cfg.shots + '/bt-' + tag + '-' + name + '.png' }); };
    await p.goto(cfg.base + '/#/m/audio');
    const card = p.locator('.au-pc', { hasText: cfg.spkName });
    try { await card.waitFor(); } catch (e) {
      if (cfg.shots) await p.screenshot({ path: cfg.shots + '/fail-' + tag + '.png' });
      ok(false, tag + ': no paired card at ' + (await p.evaluate(() => location.hash)) + ': ' + (await p.locator('#view').innerText().catch(() => '')).slice(0, 600));
      continue;
    }
    await p.waitForFunction(() => document.querySelectorAll('.au-found .au-dev').length > 0);
    const txt = await card.innerText();
    ok(/Not connected/.test(txt) && /Connect now/.test(txt) && (await card.locator('.au-forget').count()) === 1 && /Plays here/.test(txt),
      tag + ': the paired card: ' + JSON.stringify(txt));
    let rows = await p.locator('.au-found .au-dev').allInnerTexts();
    ok(rows.length && /Headset/.test(rows[0]) && !rows.some((x) => x.includes(cfg.spkName)) && !rows.some((x) => x.includes(cfg.le)) &&
      !rows.some((x) => x.includes(cfg.phone)), tag + ': Nearby, audio only: ' + JSON.stringify(rows));
    const lit = await p.locator('.au-found .au-dev', { hasText: cfg.hs }).locator('.au-bars i.on').count();
    ok(lit >= 2, tag + ': the headset\'s bars lit: ' + lit);
    const over = await p.evaluate(() => document.documentElement.scrollWidth - window.innerWidth);
    ok(over <= 1, tag + ': nothing wider than the window: ' + over);
    await shot('audio-only');
    if (tag === 'desktop') {
      await p.locator('.au-bt .learn-filter').click();
      await p.waitForFunction((le) => [...document.querySelectorAll('.au-found .au-dev')].some((e) => e.textContent.includes(le)), cfg.le, { timeout: 5000 }).catch(() => {});
      rows = await p.locator('.au-found .au-dev').allInnerTexts();
      ok(rows.some((x) => /Unnamed LE device/.test(x)) && rows.some((x) => /Somebody Phone/.test(x)), 'all devices: ' + JSON.stringify(rows));
      await shot('all');
      await p.locator('.au-bt .learn-filter').click();
      await card.getByRole('button', { name: 'Connect now' }).click();
      const got = await p.waitForFunction((n) => [...document.querySelectorAll('.au-pc')].some((e) => e.textContent.includes(n) && e.querySelector('.au-pill.ok')),
        cfg.spkName, { timeout: 20000 }).then(() => true, () => false);
      ok(got && /Disconnect/.test(await card.innerText()), 'Connect now: Connected, Disconnect offered: ' + JSON.stringify(await card.innerText()));
      await shot('connected');
    }
    await cx.close();
  }
  ok(!errors.length, 'page errors: ' + JSON.stringify(errors));
  await b.close();
  console.log(JSON.stringify(out));
})().catch((e) => { out.bad.push('the script: ' + String(e).slice(0, 500)); console.log(JSON.stringify(out)); });
