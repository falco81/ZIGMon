// The page half of test/review563_efr32_modes.py: Settings → Devices → ESP32 gateways, a gateway whose EFR32 is the Zigbee
// coordinator - its Radio mode block (the bridge's address and copy, the Zigbee2MQTT settings, the client), the switch
// dialog (the warning, REPLACE asked for) and Configure → EFR32 radio - at a desktop's width and a phone's, with
// screenshots into cfg.shots. Prints {bad, said, checked}.
const { chromium } = require('playwright');
const fs = require('fs');
const cfg = JSON.parse(process.env.H_CFG);
const out = {bad: [], said: [], checked: 0};
const ok = (cond, what) => { out.checked++; if (!cond) out.bad.push(what); return cond; };
fs.mkdirSync(cfg.shots, {recursive: true});
(async () => {
  const b = await chromium.launch();
  for (const vw of [[1440, 1200, 'desktop'], [390, 1400, 'phone']]) {
    const ctx = await b.newContext({viewport: {width: vw[0], height: vw[1]}, colorScheme: 'dark', deviceScaleFactor: vw[2] === 'phone' ? 2 : 1});
    const p = await ctx.newPage();
    const errors = [];
    p.on('pageerror', (e) => errors.push(String(e).slice(0, 300)));
    p.setDefaultTimeout(30000);
    const W = vw[2] + ': ';
    try {
      await p.goto(cfg.base + '/');
      await p.evaluate(async () => fetch('?api=login', {method: 'POST', credentials: 'same-origin',
        headers: {'Content-Type': 'application/json'}, body: JSON.stringify({name: 'owner', password: 'owner pass 12'})}));
      await p.goto(cfg.base + '/');
      await p.waitForFunction(() => window.STATE && STATE.status, null, {timeout: 20000});
      await p.evaluate(() => { showTab('control'); showControlSection('dev-devices'); });
      // (5.62.1) the gateway is a tile; its radio mode is in its sheet's Radio section
      await p.waitForFunction(() => document.querySelector('#esp-host .esp-gwt') && ((ESP.d || {}).gateways || []).some((g) => g.radio_mode), null, {timeout: 20000});
      await p.evaluate(() => espGwOpen(ESP.d.gateways.filter((g) => g.radio_mode)[0].id, 'radio'));
      await p.waitForSelector('#esp-sheet .esp-rmode', {timeout: 20000});
      await p.evaluate(() => Array.from(document.querySelectorAll('body *')).forEach((x) => {
        const c = getComputedStyle(x).position;
        if ((c === 'sticky' || c === 'fixed') && !x.closest('#zmodal') && !x.closest('#esp-sheet') && x.id !== 'toast') x.style.position = 'static';
      }));
      const blk = await p.$('#esp-sheet .esp-rmode');
      await blk.scrollIntoViewIfNeeded();
      await blk.screenshot({path: cfg.shots + '/zigmon-radio-mode-' + vw[2] + '.png'});
      const t = await p.evaluate(() => {
        const e = document.querySelector('#esp-sheet .esp-rmode');
        return {text: e.innerText, wide: e.scrollWidth > e.clientWidth + 1 || document.documentElement.scrollWidth > window.innerWidth + 1,
                code: (e.querySelector('.esp-rmode-addr code') || {}).textContent, pre: (e.querySelector('pre') || {}).textContent};
      });
      ok(t.code === 'tcp://127.0.0.1:6638', W + 'the address: ' + t.code);
      ok((t.pre || '').includes('adapter: ember'), W + 'the Zigbee2MQTT settings: ' + t.pre);
      ok(t.text.includes('192.0.2.10 since') && t.text.includes('Zigbee coordinator'), W + 'the client and the mode');
      ok(!t.wide, W + 'the block is wider than the page');
      // the switch dialog: its warning, REPLACE asked for (nothing sent without it)
      await p.evaluate(() => Array.from(document.querySelectorAll('#esp-sheet .esp-rmode .btn')).find((x) => x.textContent.includes('Switch mode')).click());
      await p.waitForSelector('#zmodal:not([hidden]) select', {timeout: 5000});
      await p.waitForTimeout(200);
      const m = await p.$('#zmodal .box');
      await m.screenshot({path: cfg.shots + '/zigmon-radio-mode-switch-' + vw[2] + '.png'});
      const mt = await p.evaluate(() => document.querySelector('#zmodal').innerText);
      ok(mt.includes('stops the Zigbee network') || mt.includes('This stops'), W + 'the warning in the dialog');
      ok(/type replace to confirm/i.test(mt), W + 'REPLACE asked for');
      // (shipped images) the Thread RCP: its image from ZIGMon's repository offered first, said what it is
      const src = await p.evaluate(() => {
        const s = document.querySelectorAll('#zmodal select');
        s[0].value = 'thread_rcp';
        s[0].dispatchEvent(new Event('change'));
        return {opts: Array.from(s[1].options).map((o) => o.value + '|' + o.textContent), value: s[1].value,
                text: document.querySelector('#zmodal').innerText};
      });
      ok(src.value === 'zigmon' && src.opts.some((o) => o.startsWith('zigmon|') && o.includes('OpenThread RCP 2.5.3.0')),
         W + 'the repository\'s image not offered: ' + JSON.stringify(src.opts));
      ok(src.text.includes('not tested by ZIGMon') && src.text.includes('from ZIGMon’s repository'), W + 'the image not said in the dialog');
      await m.screenshot({path: cfg.shots + '/zigmon-radio-mode-switch-rcp-' + vw[2] + '.png'});
      // (variants) the router: its builds from ZIGMon's repository (the standard one and the 64-children one), the RCP none
      const bl = await p.evaluate(() => {
        const s = document.querySelectorAll('#zmodal select');
        const rcp = {shown: !!s[2] && s[2].offsetParent !== null, n: s[2] ? s[2].options.length : -1};
        s[0].value = 'zigbee_router';
        s[0].dispatchEvent(new Event('change'));
        return {rcp, src: s[1].value, opts: Array.from(s[2].options).map((o) => o.value + '|' + o.textContent), shown: s[2].offsetParent !== null};
      });
      ok(!bl.rcp.shown, W + 'a build choice for the RCP: ' + JSON.stringify(bl.rcp));
      ok(bl.src === 'zigmon' && bl.shown && bl.opts.length === 2 && bl.opts[0] === '|Standard (6 end-device children)' &&
         bl.opts[1] === '64children|64 children (ZIGMon build)', W + 'the router\'s builds: ' + JSON.stringify(bl));
      const said = await p.evaluate(() => {
        const s = document.querySelectorAll('#zmodal select');
        s[2].value = '64children';
        s[2].dispatchEvent(new Event('change'));
        return document.querySelector('#zmodal').innerText;
      });
      ok(/EmberZNet router 8\.0\.3\.0 \(64 children\) from ZIGMon’s repository/.test(said), W + 'the chosen build not said: ' + said.slice(0, 600));
      let asked = null;
      await p.route('**/*', (rt) => {
        const q = rt.request();
        if (q.method() === 'POST' && (q.postData() || '').includes('"radio_mode"')) {
          asked = JSON.parse(q.postData());
          return rt.fulfill({status: 400, contentType: 'application/json', body: JSON.stringify({ok: false, error: 'held by the test'})});
        }
        return rt.continue();
      });
      await p.fill('#zmodal input[placeholder="REPLACE"]', 'REPLACE').catch(() => p.evaluate(() => {
        const i = Array.from(document.querySelectorAll('#zmodal input')).pop(); i.value = 'REPLACE'; i.dispatchEvent(new Event('input'));
      }));
      await p.evaluate(() => Array.from(document.querySelectorAll('#zmodal-foot .btn')).find((x) => x.textContent.includes('Switch')).click());
      await p.waitForTimeout(800);
      await p.unroute('**/*');
      ok(asked && asked.mode === 'zigbee_router' && asked.source === 'zigmon' && asked.variant === '64children', W + 'the switch asked: ' + JSON.stringify(asked));
      await p.evaluate(() => {
        const i = Array.from(document.querySelectorAll('#zmodal input')).pop(); if (i) i.value = '';
        const s = document.querySelectorAll('#zmodal select');
        s[0].value = 'thread_rcp';
        s[0].dispatchEvent(new Event('change'));
      });
      await p.evaluate(() => Array.from(document.querySelectorAll('#zmodal-foot .btn')).find((x) => x.textContent.includes('Switch')).click());
      await p.waitForTimeout(400);
      ok(await p.evaluate(() => !document.querySelector('#zmodal').hidden), W + 'the dialog closed without REPLACE');
      await p.evaluate(() => closeZModal());
      // Configure → EFR32 radio: the radio mode block first
      await p.evaluate(() => Array.from(document.querySelectorAll('#esp-sheet .esp-cfg-btn')).find((x) => !x.disabled).click());
      await p.waitForSelector('#zmodal .espcfg-tab', {timeout: 15000});
      await p.evaluate(() => Array.from(document.querySelectorAll('#zmodal .espcfg-tab')).find((x) => x.dataset.tab === 'efr32radio').click());
      await p.waitForSelector('#zmodal .esp-rmode.in-cfg', {timeout: 5000});
      const cm = await p.$('#zmodal .box');
      await cm.screenshot({path: cfg.shots + '/zigmon-configure-efr32-' + vw[2] + '.png'});
      ok(await p.evaluate(() => !!Array.from(document.querySelectorAll('#zmodal .espcfg-f')).find((x) => x.dataset.key === 'bridge_allow')),
         W + 'the bridge\'s allowed clients in Configure');
    } catch (e) {
      ok(false, W + String(e).slice(0, 300));
    }
    ok(!errors.length, W + 'page errors: ' + errors.join(' | '));
    await ctx.close();
  }
  await b.close();
  console.log(JSON.stringify(out));
})();
