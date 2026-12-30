// The page half of test/review5951_wifi_radio.py: the gateway's Wi-Fi page has a Radio card - the TX power from the
// gateway's steps (Automatic first), power save - and Save tries the new power with every other network setting as it
// is. A desktop and a phone. Prints {bad, checked}.
const { chromium } = require('playwright');
const fs = require('fs');
const cfg = JSON.parse(process.env.H_CFG);
const out = {bad: [], checked: 0};
const ok = (cond, what) => { out.checked++; if (!cond) out.bad.push(what); return cond; };
fs.mkdirSync(cfg.shots, {recursive: true});
(async () => {
  const b = await chromium.launch();
  for (const vw of [[1440, 1000, 'desktop'], [390, 844, 'phone']]) {
    const ctx = await b.newContext({viewport: {width: vw[0], height: vw[1]}, deviceScaleFactor: 2});
    const p = await ctx.newPage();
    const errors = [], posts = [];
    p.on('pageerror', (e) => errors.push(String(e).slice(0, 300)));
    p.on('request', (r) => { if (r.method() === 'POST' && /\/api\/net$/.test(r.url())) posts.push(JSON.parse(r.postData() || '{}')); });
    p.setDefaultTimeout(20000);
    const W = vw[2] + ': ';
    try {
      await p.goto(cfg.base + '/', {waitUntil: 'domcontentloaded'});
      await p.evaluate(() => { location.hash = '#/wifi'; });
      await p.waitForSelector('button[data-act=wifi-radio]', {timeout: 20000});
      const s = await p.evaluate(() => {
        const btn = document.querySelector('button[data-act=wifi-radio]'), card = btn.closest('.card');
        const sel = card.querySelector('select');
        return {title: card.querySelector('h2').textContent, opts: [...sel.options].map((o) => o.value), now: sel.value,
                ps: !!card.querySelector('input[type=checkbox]'), wide: document.documentElement.scrollWidth > window.innerWidth + 1};
      });
      ok(/Wi-Fi radio/.test(s.title) && /19\.5 dBm now/.test(s.title), W + 'the Radio card and the power now: ' + s.title);
      ok(s.opts[0] === 'auto' && s.opts.indexOf('8.5') > 0 && s.opts.indexOf('2') > 0, W + 'the steps, Automatic first: ' + s.opts);
      ok(s.ps, W + 'power save');
      ok(!s.wide, W + 'the page scrolls sideways');
      const want = s.now === '8.5' ? '7' : '8.5';
      await p.selectOption('button[data-act=wifi-radio] >> xpath=ancestor::div[contains(@class,"card")] >> select', want);
      await p.click('button[data-act=wifi-radio]');
      await p.waitForSelector('#sheet:not([hidden]) button.primary', {timeout: 8000});
      await p.click('#sheet:not([hidden]) button.primary');
      for (let i = 0; i < 40 && !posts.length; i++) await new Promise((r) => setTimeout(r, 150));
      const last = posts[posts.length - 1] || {};
      ok(last.tx_power === want && 'hostname' in last && 'mode' in last && 'dns_mode' in last,
         W + 'Save tries the new power with the other settings as they are: ' + JSON.stringify(last));
      // (1.15.8) the Bluetooth radio beside it: its TX power from the steps, the strongest by default, taken at once
      const bl = await p.evaluate(() => {
        const btn = document.querySelector('button[data-act=ble-radio]'); if (!btn) return null;
        const card = btn.closest('.card'), sel = card.querySelector('select');
        return {title: card.querySelector('h2').textContent, opts: [...sel.options].map((o) => o.value), now: sel.value};
      });
      ok(bl && /Bluetooth radio/.test(bl.title) && bl.opts[0] === '9' && bl.opts.indexOf('-12') >= 0,
         W + 'the Bluetooth radio card, its steps strongest first: ' + JSON.stringify(bl));
      if (bl) {
        const want2 = bl.now === '3' ? '0' : '3';
        const blePosts = [];
        p.on('request', (r) => { if (r.method() === 'POST' && /\/api\/system\/ble$/.test(r.url())) blePosts.push(JSON.parse(r.postData() || '{}')); });
        await p.selectOption('button[data-act=ble-radio] >> xpath=ancestor::div[contains(@class,"card")] >> select', want2);
        await p.click('button[data-act=ble-radio]');
        for (let i = 0; i < 40 && !blePosts.length; i++) await new Promise((r) => setTimeout(r, 150));
        ok(blePosts.length && blePosts[0].tx_dbm === Number(want2), W + 'Save sends the Bluetooth power as a number: ' + JSON.stringify(blePosts));
      }
      await p.screenshot({path: cfg.shots + '/wifi-radio-' + vw[2] + '.png', fullPage: true});
      // the Network page has them no more (one place): a link to the Wi-Fi page instead
      await p.evaluate(() => { location.hash = '#/net'; });
      await p.waitForFunction(() => /is on the/.test(document.body.innerText) || /Wi-Fi TX power/.test(document.body.innerText), null, {timeout: 20000}).catch(() => {});
      const net = await p.evaluate(() => ({txt: document.body.innerText,
        sel: [...document.querySelectorAll('select')].some((x) => [...x.options].some((o) => /dBm/.test(o.textContent)))}));
      ok(!net.sel && !/Wi-Fi TX power/.test(net.txt) && /radio - its TX power and power save - is on the/.test(net.txt),
         W + 'the Network page: no TX power any more, a link to the Wi-Fi page: ' + JSON.stringify(net.sel) + ' ' + (net.txt.match(/.{0,60}(TX power|is on the).{0,60}/g) || []).join(' / '));
      ok(!errors.length, W + 'page errors: ' + JSON.stringify(errors));
    } catch (e) {
      out.bad.push(W + 'the run: ' + String(e).slice(0, 400));
    }
    await ctx.close();
  }
  await b.close();
  console.log(JSON.stringify(out));
})();
