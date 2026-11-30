// The page half of test/review566_rimg_switch.py: Settings → Devices → Firmware → Radio mode images - the Running on
// column (a row run by 100 gateways: the first two and "+98 more", the list opened and searched; three names in full),
// the Switch… dialog (the gateways of the image's board, why one cannot, the filter, All shown, now → then, what stops,
// REPLACE; 100 gateways: a list that scrolls), its request (one gateway) and the progress - at a desktop's width and a
// phone's, screenshots into cfg.shots. Prints {bad, said, checked}.
const { chromium } = require('playwright');
const fs = require('fs');
const cfg = JSON.parse(process.env.H_CFG);
const out = {bad: [], said: [], checked: 0};
const ok = (cond, what) => { out.checked++; if (!cond) out.bad.push(what); return cond; };
fs.mkdirSync(cfg.shots, {recursive: true});
const N = cfg.names, I = cfg.ids;
(async () => {
  const b = await chromium.launch();
  for (const vw of [[1440, 1300, 'desktop'], [390, 1500, 'phone']]) {
    const ctx = await b.newContext({viewport: {width: vw[0], height: vw[1]}, colorScheme: 'dark', deviceScaleFactor: vw[2] === 'phone' ? 2 : 1});
    const p = await ctx.newPage();
    const errors = [], posts = [];
    p.on('pageerror', (e) => errors.push(String(e).slice(0, 300)));
    p.on('request', (r) => { if (r.method() === 'POST' && /api=esp-admin/.test(r.url())) { try { posts.push(JSON.parse(r.postData() || '{}')); } catch (e) {} } });
    p.setDefaultTimeout(30000);
    const W = vw[2] + ': ';
    try {
      await p.goto(cfg.base + '/');
      await p.evaluate(async () => fetch('?api=login', {method: 'POST', credentials: 'same-origin',
        headers: {'Content-Type': 'application/json'}, body: JSON.stringify({name: 'owner', password: 'owner pass 12'})}));
      await p.goto(cfg.base + '/');
      await p.waitForFunction(() => window.STATE && STATE.status, null, {timeout: 20000});
      await p.evaluate(() => { showTab('control'); showControlSection('dev-devices'); });
      await p.waitForSelector('#esp-fw-host .espfw-rimg [data-rimg]', {timeout: 20000});
      await p.evaluate(() => Array.from(document.querySelectorAll('body *')).forEach((x) => {
        const c = getComputedStyle(x).position;
        if ((c === 'sticky' || c === 'fixed') && !x.closest('#zmodal') && x.id !== 'toast') x.style.position = 'static';
      }));
      // Running on, as the gateways said it
      const t = await p.evaluate((c) => {
        const box = document.querySelector('#esp-fw-host .espfw-rimg');
        const on = (id) => { const r = box.querySelector('[data-rimg="' + id + '"] .espfw-on'); return r ? Array.from(r.querySelectorAll('.esp-gwpill.on')).map((x) => x.textContent) : null; };
        return {head: Array.from(box.querySelectorAll('.espfw-th span')).map((x) => x.textContent), rcp: on(c.rcp), ncp: on(c.ncp), r64: on(c.r64),
                sw: Array.from(box.querySelectorAll('.espfw-rimg-sw')).map((x) => [x.textContent.trim(), x.disabled])};
      }, cfg);
      ok(t.head.indexOf('Running on') === 5, W + 'the column: ' + JSON.stringify(t.head));
      // (the desktop's pass switches Attic to the coordinator: the phone's sees it there)
      const desk = vw[2] === 'desktop';
      ok(JSON.stringify(t.rcp) === JSON.stringify(desk ? [N.a] : []), W + 'the RCP runs on: ' + JSON.stringify(t.rcp));
      ok(JSON.stringify((t.ncp || []).slice().sort()) === JSON.stringify(desk ? [N.d] : [N.a, N.d]), W + 'the coordinator runs on: ' + JSON.stringify(t.ncp));
      ok(JSON.stringify((t.r64 || []).slice().sort()) === JSON.stringify([N.b, N.c]), W + 'the 64-children router runs on: ' + JSON.stringify(t.r64));
      ok(t.sw.length === 4 && t.sw.every((x) => /Switch…/.test(x[0]) && !x[1]), W + 'the Switch… buttons: ' + JSON.stringify(t.sw));
      const shot = await p.$('#esp-fw-host .espfw-rimg');
      await shot.scrollIntoViewIfNeeded();
      await shot.screenshot({path: cfg.shots + '/zigmon-rimg-running-' + vw[2] + '.png'});
      // the component: three in full, four as two and "+2 more"
      const c3 = await p.evaluate(() => {
        const a = espRunOn(['x1', 'x2', 'x3'], 't3'), b4 = espRunOn(['y1', 'y2', 'y3', 'y4'], 't4'), z = espRunOn([], 't0');
        return {a: a.textContent, am: !!a.querySelector('.more'), b: Array.from(b4.querySelectorAll(':scope > .esp-gwpill')).map((x) => x.textContent),
                z: z.textContent, words: espRunOnWords(['p', 'q', 'r', 's', 't'])};
      });
      ok(c3.a === 'x1x2x3' && !c3.am, W + 'three names: ' + JSON.stringify(c3));
      ok(JSON.stringify(c3.b) === JSON.stringify(['y1', 'y2', '+2 more']), W + 'four names: ' + JSON.stringify(c3.b));
      ok(c3.z === 'none' && c3.words === 'p, q and 3 more', W + 'none / in words: ' + JSON.stringify(c3));
      // a row run by 100 gateways: compact, the list opened, searched
      const h = await p.evaluate((c) => {
        const names = [];
        const before = document.querySelector('#esp-fw-host [data-rimg="' + c.r64 + '"]').getBoundingClientRect().height;
        for (let i = 1; i <= 100; i++) names.push('gw-' + String(i).padStart(3, '0'));
        const f = espFwData().radio.filter((x) => x.id === c.r64)[0];
        f.running_on = names;
        ESP.fwSig = 'x'; ESP.runOn = {};
        drawEspFw();
        const row = document.querySelector('#esp-fw-host [data-rimg="' + c.r64 + '"]');
        const on = row.querySelector('.espfw-on');
        const other = document.querySelector('#esp-fw-host [data-rimg="' + c.rcp + '"]');
        const res = {before: before, pills: Array.from(on.querySelectorAll(':scope > .esp-gwpill')).map((x) => x.textContent), onH: on.getBoundingClientRect().height,
                     rowH: row.getBoundingClientRect().height, otherH: other.getBoundingClientRect().height,
                     popHidden: on.querySelector('.espfw-on-all').hidden};
        on.querySelector('.more').click();
        const pop = on.querySelector('.espfw-on-all');
        res.open = !pop.hidden && pop.getBoundingClientRect().height > 0;
        res.all = pop.querySelectorAll('.espfw-on-list .esp-gwpill').length;
        res.listH = pop.querySelector('.espfw-on-list').getBoundingClientRect().height;
        res.less = on.querySelector('.more').textContent;
        res.cnt = pop.querySelector('.espfw-on-n').textContent;
        const q = pop.querySelector('input');
        q.value = 'gw-07'; q.dispatchEvent(new Event('input'));
        res.found = Array.from(pop.querySelectorAll('.espfw-on-list .esp-gwpill')).map((x) => x.textContent);
        res.cnt2 = pop.querySelector('.espfw-on-n').textContent;
        // kept open, and what was typed, across a redraw
        ESP.fwSig = 'y'; drawEspFw();
        const on2 = document.querySelector('#esp-fw-host [data-rimg="' + c.r64 + '"] .espfw-on');
        res.kept = !on2.querySelector('.espfw-on-all').hidden && on2.querySelector('.espfw-on-all input').value === 'gw-07'
          && on2.querySelectorAll('.espfw-on-list .esp-gwpill').length === 10;
        res.wide = document.documentElement.scrollWidth > window.innerWidth + 1;
        // (the phone's control-nav scrolls sideways on its own, before any of this: only this card is looked at)
        res.who = Array.from(document.querySelectorAll('#esp-fw-host *')).filter((x) => x.getBoundingClientRect().right > window.innerWidth + 1 && !x.querySelector('*'))
          .slice(0, 4).map((x) => x.tagName + '.' + x.className + ' ' + Math.round(x.getBoundingClientRect().right));
        return res;
      }, cfg);
      ok(JSON.stringify(h.pills) === JSON.stringify(['gw-001', 'gw-002', '+98 more']), W + '100 gateways: ' + JSON.stringify(h.pills));
      ok(h.onH < 60 && h.popHidden, W + 'the cell of 100 is ' + h.onH + ' px high');
      ok(h.rowH <= h.before + 30, W + 'the row of 100 (' + h.rowH + ' px) much higher than with two (' + h.before + ' px)');
      ok(h.open && h.all === 100 && h.less === 'Show fewer' && h.cnt === '100 gateways', W + 'the list opened: ' + JSON.stringify(h));
      ok(h.listH <= 182, W + 'the opened list is ' + h.listH + ' px high (it scrolls past 180)');
      ok(h.found.length === 10 && h.found[0] === 'gw-070' && h.cnt2 === '10 of 100 gateways', W + 'searched: ' + JSON.stringify([h.found, h.cnt2]));
      ok(h.kept, W + 'the open list not kept across a redraw');
      ok(!h.who.length, W + 'the card runs past the page: ' + JSON.stringify(h.who));
      await (await p.$('#esp-fw-host .espfw-rimg')).screenshot({path: cfg.shots + '/zigmon-rimg-running-100-' + vw[2] + '.png'});
      // the real data back
      await p.evaluate(async () => { ESP.runOn = {}; const d = await api('esp-admin'); ESP.d = d; ESP.fwSig = ''; drawEsp(); });
      await p.waitForTimeout(300);

      // Switch… on the coordinator's image
      await p.evaluate((c) => document.querySelector('#esp-fw-host [data-rimg="' + c.ncp + '"] .espfw-rimg-sw').click(), cfg);
      await p.waitForSelector('#zmodal:not([hidden]) .espfw-rimg-pick', {timeout: 5000});
      const dl = await p.evaluate(() => {
        const m = document.querySelector('#zmodal');
        return {title: m.querySelector('#zmodal-title').textContent, lead: m.querySelector('.lead').textContent,
                rows: Array.from(m.querySelectorAll('.espfw-rimg-pick .espfw-gw')).map((r) => ({gw: r.dataset.gw, off: r.classList.contains('off'),
                  text: r.textContent.replace(/\s+/g, ' ').trim(), dis: (r.querySelector('input') || {}).disabled})),
                warnHidden: m.querySelector('.espfw-down').hidden, cnt: m.querySelector('.espfw-rimg-n').textContent, text: m.innerText};
      });
      ok(/Switch radios to Zigbee coordinator \(EmberZNet NCP\) 8\.0\.3\.0/.test(dl.title), W + 'the title: ' + dl.title);
      ok(/SHA-256/.test(dl.lead) && /bootloader/.test(dl.lead), W + 'the lead: ' + dl.lead);
      ok(dl.rows.length === 5, W + 'the gateways of the board: ' + JSON.stringify(dl.rows));
      const row = (k) => dl.rows.filter((r) => r.gw === I[k])[0] || {};
      ok(row('old').off && row('old').dis && /no radio modes/.test(row('old').text), W + 'the older gateway: ' + JSON.stringify(row('old')));
      ok(row('d').off && /runs it already/.test(row('d').text), W + 'the one that runs it: ' + JSON.stringify(row('d')));
      ok(dl.warnHidden && /^0 of \d chosen/.test(dl.cnt), W + 'nothing chosen yet: ' + dl.cnt);
      ok(/Type REPLACE to confirm/i.test(dl.text), W + 'REPLACE asked for');
      if (vw[2] === 'desktop') {
        ok(!row('a').off && /Thread RCP \(OpenThread\) 2\.5\.3\.0 → Zigbee coordinator \(EmberZNet NCP\) 8\.0\.3\.0/.test(row('a').text), W + 'Attic now → then: ' + row('a').text);
        ok(!row('b').off && /64 children\) → Zigbee coordinator/.test(row('b').text), W + 'Barn now → then: ' + row('b').text);
        ok(dl.rows[0].gw !== I.old && dl.rows[dl.rows.length - 1].off, W + 'the ones that can first: ' + JSON.stringify(dl.rows.map((r) => r.gw)));
      }
      // the filter, All shown, what stops
      const f1 = await p.evaluate(() => {
        const m = document.querySelector('#zmodal'), q = m.querySelector('.espfw-rimg-q');
        q.value = 'cellar'; q.dispatchEvent(new Event('input'));
        const one = Array.from(m.querySelectorAll('.espfw-rimg-pick .espfw-gw')).map((r) => r.textContent);
        const cnt1 = m.querySelector('.espfw-rimg-n').textContent;
        q.value = 'thread'; q.dispatchEvent(new Event('input'));
        const byMode = m.querySelectorAll('.espfw-rimg-pick .espfw-gw').length;
        q.value = ''; q.dispatchEvent(new Event('input'));
        Array.from(m.querySelectorAll('.espfw-pick-tools .btn')).find((x) => x.textContent === 'All shown').click();
        const w = m.querySelector('.espfw-down');
        return {one, cnt1, byMode, chosen: m.querySelectorAll('.espfw-rimg-pick .espfw-gw input:checked').length, warn: w.hidden ? '' : w.textContent,
                go: document.querySelector('#zmodal-foot .btn.primary').textContent, cnt: m.querySelector('.espfw-rimg-n').textContent};
      });
      ok(f1.one.length === 1 && /Cellar/.test(f1.one[0]) && /1 of 5 shown/.test(f1.cnt1), W + 'found by name: ' + JSON.stringify(f1));
      if (vw[2] === 'desktop') {
        ok(f1.byMode === 1, W + 'found by mode (thread): ' + f1.byMode);
        ok(f1.chosen === 3 && f1.go === 'Switch 3 gateways', W + 'All shown: ' + JSON.stringify(f1));
        ok(/their radios do: a Zigbee coordinator/.test(f1.warn) && /BLE receive and send, the 2\.4 GHz remotes, the spectrum/.test(f1.warn), W + 'what stops: ' + f1.warn);
        ok(/Attic stick: This stops the Thread network/.test(f1.warn) && /Barn stick and|Barn stick, Cellar stick: This takes the router out/.test(f1.warn),
           W + 'each mode left: ' + f1.warn);
      }
      const m1 = await p.$('#zmodal .box');
      await m1.screenshot({path: cfg.shots + '/zigmon-rimg-switch-' + vw[2] + '.png'});
      const wideDlg = await p.evaluate(() => { const b = document.querySelector('#zmodal-body'); return b.scrollWidth > b.clientWidth + 1 ? 'body ' + b.scrollWidth + ' > ' + b.clientWidth : ''; });
      ok(!wideDlg, W + 'the dialog is wider than it: ' + wideDlg);
      if (vw[2] === 'desktop') {
        // only Attic; no REPLACE: nothing asked
        await p.evaluate((c) => {
          const m = document.querySelector('#zmodal');
          Array.from(m.querySelectorAll('.espfw-pick-tools .btn')).find((x) => x.textContent === 'None').click();
          m.querySelector('.espfw-gw[data-gw="' + c.ids.a + '"] input').click();
        }, cfg);
        const n0 = posts.length;
        await p.click('#zmodal-foot .btn.primary');
        await p.waitForTimeout(400);
        const said = await p.evaluate(() => (document.querySelector('#zmodal .zm-said') || {}).textContent || '');
        ok(/REPLACE/.test(said) && !posts.slice(n0).some((x) => x.action === 'rmode_switch'), W + 'sent without REPLACE: ' + said);
        await p.fill('#zmodal input[placeholder="REPLACE"]', 'REPLACE');
        await p.click('#zmodal-foot .btn.primary');
        // espGo may ask once more: take it
        await p.waitForTimeout(500);
        const sw = posts.filter((x) => x.action === 'rmode_switch');
        ok(sw.length === 1 && JSON.stringify(sw[0].ids) === JSON.stringify([I.a]) && sw[0].fw === cfg.ncp && sw[0].confirm === 'REPLACE',
           W + 'the request: ' + JSON.stringify(sw));
        await p.waitForFunction(() => /Switching radios/.test((document.querySelector('#zmodal-title') || {}).textContent || ''), null, {timeout: 10000});
        await p.waitForFunction(() => /1 of 1 switched/.test(document.querySelector('#zmodal').innerText), null, {timeout: 40000}).catch(() => {});
        const pg = await p.evaluate(() => document.querySelector('#zmodal').innerText);
        ok(/1 of 1 switched/.test(pg) && /Radio mode · Zigbee coordinator \(EmberZNet NCP\) 8\.0\.3\.0/.test(pg) && /Installed/.test(pg), W + 'the progress: ' + pg.slice(0, 500));
        await (await p.$('#zmodal .box')).screenshot({path: cfg.shots + '/zigmon-rimg-switch-progress-' + vw[2] + '.png'});
        await p.evaluate(() => closeZModal());
      } else {
        await p.evaluate(() => closeZModal());
      }
      // 100 gateways in the dialog: a list that scrolls, found by name
      const big = await p.evaluate((c) => {
        const gws = ESP.d.gateways, b0 = gws.filter((g) => g.id === c.ids.b)[0];
        for (let i = 1; i <= 100; i++) gws.push(Object.assign({}, b0, {id: 'f00000000' + String(i).padStart(3, '0'), name: 'Field gw ' + String(i).padStart(3, '0')}));
        espRimgSwitchDialog(espFwData().radio.filter((x) => x.id === c.ncp)[0]);
        const m = document.querySelector('#zmodal'), list = m.querySelector('.espfw-rimg-pick');
        const res = {rows: list.querySelectorAll('.espfw-gw').length, sh: list.scrollHeight, ch: list.clientHeight, vh: window.innerHeight,
                     box: m.querySelector('.box').getBoundingClientRect().height};
        const q = m.querySelector('.espfw-rimg-q');
        q.value = 'field gw 05'; q.dispatchEvent(new Event('input'));
        Array.from(m.querySelectorAll('.espfw-pick-tools .btn')).find((x) => x.textContent === 'All shown').click();
        res.found = list.querySelectorAll('.espfw-gw').length;
        res.cnt = m.querySelector('.espfw-rimg-n').textContent;
        res.go = document.querySelector('#zmodal-foot .btn.primary').textContent;
        return res;
      }, cfg);
      ok(big.rows === 105 && big.sh > big.ch + 100 && big.ch <= big.vh * 0.5 + 2, W + '100 in the dialog: ' + JSON.stringify(big));
      ok(big.found === 10 && /^10 of \d+ chosen · 10 of 105 shown/.test(big.cnt) && big.go === 'Switch 10 gateways', W + 'found and chosen among 100: ' + JSON.stringify(big));
      await (await p.$('#zmodal .box')).screenshot({path: cfg.shots + '/zigmon-rimg-switch-100-' + vw[2] + '.png'});
      await p.evaluate(() => closeZModal());
      await p.evaluate(async () => { const d = await api('esp-admin'); ESP.d = d; ESP.fwSig = ''; drawEsp(); });
      ok(!errors.length, W + 'page errors: ' + errors.join(' | '));
    } catch (e) {
      ok(false, W + 'threw: ' + String(e).slice(0, 400));
    }
    await ctx.close();
  }
  await b.close();
  console.log(JSON.stringify(out));
})().catch((e) => { out.bad.push('the script: ' + String(e).slice(0, 500)); console.log(JSON.stringify(out)); process.exit(0); });
