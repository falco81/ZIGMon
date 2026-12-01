// The page half of test/review5624_request_answer.py: a gateway's install request waiting for an administrator, on
// Settings → Devices (the Firmware section's notice "<gateway> asks for <image> - Send now · Ignore"), on its tile (the
// "Asks for an image" badge, counted in Needs attention) and on its card's sheet; Send now runs it (one click) and the
// notice goes. A desktop's width and a phone's, screenshots into cfg.shots. Prints {bad, checked}.
const { chromium } = require('playwright');
const fs = require('fs');
const cfg = JSON.parse(process.env.H_CFG);
const out = {bad: [], checked: 0};
const ok = (cond, what) => { out.checked++; if (!cond) out.bad.push(what); return cond; };
fs.mkdirSync(cfg.shots, {recursive: true});
(async () => {
  const b = await chromium.launch();
  for (const vw of [[1440, 1100, 'desktop'], [390, 1400, 'phone']]) {
    const ctx = await b.newContext({viewport: {width: vw[0], height: vw[1]}, colorScheme: 'dark', deviceScaleFactor: 2});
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
      await p.waitForSelector('#esp-fw-host .espreq', {timeout: 20000});
      await p.evaluate(() => Array.from(document.querySelectorAll('body *')).forEach((x) => {
        const c = getComputedStyle(x).position;
        if ((c === 'sticky' || c === 'fixed') && !x.closest('#zmodal') && !x.closest('#esp-sheet') && x.id !== 'toast') x.style.position = 'static';
      }));
      const n = await p.$('#esp-fw-host .espreq');
      await n.scrollIntoViewIfNeeded();
      const fwBox = await p.$('#esp-fw-host .espfw');
      await p.evaluate(() => { const f = document.querySelector('#esp-fw-host .espfw'); f.querySelectorAll('.espfw-repo, .espfw-drop').forEach((x) => x.remove()); });
      await fwBox.screenshot({path: cfg.shots + '/zigmon-pending-firmware-' + vw[2] + '.png'});
      const t = await p.evaluate(() => {
        const e = document.querySelector('#esp-fw-host .espreq');
        return {text: e.innerText, btns: Array.from(e.querySelectorAll('button')).map((x) => x.textContent.trim()),
                wide: document.documentElement.scrollWidth > window.innerWidth + 1};
      });
      ok(t.text.includes('ZigmonSLZB-GW asks for Zigbee router (EmberZNet) 8.0.3.0 (64 children)'), W + 'the notice: ' + t.text);
      ok(t.text.includes('install requests from gateways are ignored'), W + 'why it waits');
      ok(t.btns.join('|') === 'Send now|Ignore', W + 'its buttons: ' + t.btns.join('|'));
      ok(!t.wide, W + 'the page is wider than the screen');
      // the tile: the badge, counted in Needs attention
      const tile = await p.evaluate(() => {
        const g = document.querySelector('#esp-host [data-gw="' + ESP.d.gateways.find((x) => x.name === 'ZigmonSLZB-GW').id + '"]');
        const chip = document.querySelector('.esp-gwf-b.attention .n');
        return {text: g ? g.innerText : '', n: chip ? Number(chip.textContent) : -1};
      });
      ok(tile.text.includes('Asks for an image'), W + 'the tile\'s badge: ' + tile.text.slice(0, 200));
      ok(tile.n >= 1, W + 'Needs attention: ' + tile.n);
      const tl = await p.$('#esp-host [data-gw]');
      if (tl && vw[2] === 'desktop') await tl.screenshot({path: cfg.shots + '/zigmon-pending-tile-' + vw[2] + '.png'});
      // the gateway's sheet: on top of its overview and of its Radio section
      await p.evaluate(() => espGwOpen(ESP.d.gateways.find((x) => x.name === 'ZigmonSLZB-GW').id, 'radio'));
      await p.waitForSelector('#esp-sheet .esp-sh-sec[data-sec="radio"] .espreq', {timeout: 10000});
      const sh = await p.$('#esp-sheet .esp-sh-box');
      await sh.screenshot({path: cfg.shots + '/zigmon-pending-sheet-' + vw[2] + '.png'});
      ok(await p.evaluate(() => !!document.querySelector('#esp-sheet .esp-sh-sec[data-sec="overview"] .espreq')), W + 'not on the overview');
      if (vw[2] === 'phone') {
        // Send now: one click, the notice goes
        await p.evaluate(() => Array.from(document.querySelectorAll('#esp-sheet .esp-sh-sec[data-sec="radio"] .espreq button')).find((x) => x.textContent.includes('Send now')).click());
        await p.waitForFunction(() => !document.querySelector('#esp-sheet .espreq') && !document.querySelector('#esp-fw-host .espreq'), null, {timeout: 10000})
          .then(() => ok(true, ''), () => ok(false, W + 'the notice stayed after Send now'));
      }
      await p.evaluate(() => espSheetClose());
    } catch (e) {
      ok(false, W + 'the page: ' + String(e).slice(0, 400));
    }
    ok(!errors.length, W + 'page errors: ' + errors.join(' / '));
    await ctx.close();
  }
  await b.close();
  console.log(JSON.stringify(out));
})();
