// The page half of test/review568_radio_other_mode.py: a gateway whose EFR32 runs a Zigbee router (64 children, assumed
// running) - its Running on pill marked assumed, its tile without a radio update badge, its sheet's Radio section saying
// the mode (never "nothing answers" nor "Update available"), the radio update dialog never choosing it; a finished job's
// Clear (gone after a reload too). Desktop and phone; screenshots (device scale 2) into cfg.shots. Prints {bad, said, checked}.
const { chromium } = require('playwright');
const fs = require('fs');
const cfg = JSON.parse(process.env.H_CFG);
const out = {bad: [], said: [], checked: 0};
const ok = (cond, what) => { out.checked++; if (!cond) out.bad.push(what); return cond; };
fs.mkdirSync(cfg.shots, {recursive: true});
const N = cfg.names, I = cfg.ids;
(async () => {
  const b = await chromium.launch();
  for (const vw of [[1920, 1080, 'desktop'], [390, 844, 'phone']]) {
    const desk = vw[2] === 'desktop';
    const ctx = await b.newContext({viewport: {width: vw[0], height: vw[1]}, colorScheme: 'dark', deviceScaleFactor: 2});
    const p = await ctx.newPage();
    const errors = [];
    p.on('pageerror', (e) => errors.push(String(e).slice(0, 300)));
    p.setDefaultTimeout(30000);
    const W = vw[2] + ': ';
    const shot = async (name, sel) => {
      try {
        const path = cfg.shots + '/' + vw[2] + '-' + name + '.png';
        if (sel) { const e = await p.$(sel); await e.scrollIntoViewIfNeeded(); await e.screenshot({path}); } else await p.screenshot({path});
      } catch (e) { out.said.push('shot ' + name + ': ' + String(e).slice(0, 160)); }
    };
    const devices = async (r) => {
      await p.goto(cfg.base + '/?r=' + r);
      await p.waitForFunction(() => window.STATE && STATE.status, null, {timeout: 20000});
      await p.evaluate(() => { showTab('control'); showControlSection('dev-devices'); });
      await p.waitForSelector('#esp-fw-host [data-rimg]', {timeout: 20000});
      await p.waitForFunction((n) => document.querySelectorAll('#esp-host .esp-gwt, #esp-host .esp-gwl').length === n, 3, {timeout: 20000});
    };
    try {
      await p.goto(cfg.base + '/');
      await p.evaluate(async () => fetch('?api=login', {method: 'POST', credentials: 'same-origin',
        headers: {'Content-Type': 'application/json'}, body: JSON.stringify({name: 'owner', password: 'owner pass 12'})}));
      await devices(1);

      // ---- Running on: the router's gateway on its build's row, marked assumed; ZIGMon radio 1.0.2 on none ----
      const ro = await p.evaluate((c) => {
        const row = (sel) => document.querySelector('#esp-fw-host ' + sel);
        const pills = (r) => Array.from(r.querySelectorAll('.espfw-on > .esp-gwpill:not(.more)')).map((x) => ({t: x.textContent, mark: getComputedStyle(x, '::after').content, a: x.classList.contains('assumed'), title: x.title || x.dataset.said || ''}));
        const r64 = row('[data-rimg="' + c.r64 + '"]'), rstd = row('[data-rimg="' + c.rstd + '"]'), rfw = row('[data-rfw="' + c.rfw + '"]');
        return {r64: pills(r64), rstd: pills(rstd), rfw: rfw.querySelector('.espfw-on').textContent};
      }, cfg);
      ok(ro.r64.length === 1 && ro.r64[0].t === N.r64 && ro.r64[0].a && /assumed running/.test(ro.r64[0].title) && /assumed/.test(ro.r64[0].mark),
        W + 'the 64-children router\'s Running on: ' + JSON.stringify(ro.r64));
      ok(ro.rstd.length === 1 && ro.rstd[0].t === N.rstd && !ro.rstd[0].a, W + 'the standard router\'s Running on: ' + JSON.stringify(ro.rstd));
      ok(ro.rfw === 'none', W + 'ZIGMon radio 1.0.2 Running on: ' + ro.rfw);
      await shot('radio-images', '#esp-fw-host .espfw-rimg');

      // ---- the tiles: no radio update badge on a router; the ZIGMon radio gateway still has one ----
      const tb = await p.evaluate((c) => {
        const bs = (id) => Array.from(document.querySelectorAll('#esp-host [data-gw="' + id + '"] .esp-gwb, #esp-host [data-gw="' + id + '"] .esp-gwt-sl .esp-gwt-sw')).map((x) => x.textContent);
        const rr = (id) => (document.querySelector('#esp-host [data-gw="' + id + '"] .esp-gwt-r') || {}).textContent || '';
        return {r64: bs(c.ids.r64), zr: bs(c.ids.zr), r64r: rr(c.ids.r64)};
      }, cfg);
      ok(!tb.r64.some((x) => /Radio/.test(x)), W + 'the router\'s tile badges: ' + JSON.stringify(tb.r64));
      ok(tb.zr.indexOf('Radio 1.0.2') >= 0, W + 'the ZIGMon radio gateway\'s tile badges: ' + JSON.stringify(tb.zr));
      if (tb.r64r) ok(/Zigbee router \(EmberZNet\) 8\.0\.3\.0 \(64 children\)/.test(tb.r64r), W + 'the router\'s tile radio: ' + tb.r64r);

      // ---- the job panel: a finished job, cleared ----
      const jb = await p.evaluate((c) => {
        const box = document.querySelector('#esp-fw-host .espfw-batch[data-batch="' + c.job + '"]');
        const x = box && box.querySelector('.espfw-clear');
        return {box: !!box, clear: x ? x.textContent.trim() : null};
      }, cfg);
      if (desk) ok(jb.box && jb.clear === 'Clear', W + 'the finished job and its Clear: ' + JSON.stringify(jb));
      else ok(!jb.box, W + 'the job cleared on the desktop is back on the phone');
      if (desk) {
        await shot('job', '#esp-fw-host .espfw-batch');
        await p.click('#esp-fw-host .espfw-batch[data-batch="' + cfg.job + '"] .espfw-clear');
        await p.waitForFunction((j) => !document.querySelector('#esp-fw-host .espfw-batch[data-batch="' + j + '"]'), cfg.job, {timeout: 10000})
          .then(() => ok(true, ''), () => ok(false, W + 'the job panel stayed after Clear'));
      }
      await devices(2);
      ok(!(await p.$('#esp-fw-host .espfw-batch[data-batch="' + cfg.job + '"]')), W + 'the cleared job is back after a reload');

      // ---- the sheet's Radio section ----
      await p.goto(cfg.base + '/?r=3#control/dev-devices/gw-' + I.r64 + '/radio');
      await p.waitForSelector('#esp-sheet:not([hidden])', {timeout: 20000});
      await p.waitForSelector('#esp-sheet .esp-sh-sec[data-sec="radio"] .esp-rmode', {timeout: 20000});
      const rd = await p.evaluate(() => {
        const sec = document.querySelector('#esp-sheet .esp-sh-sec[data-sec="radio"]');
        const fact = Array.from(sec.querySelectorAll('.esp-fact')).map((f) => f.textContent);
        const blocks = Array.from(sec.querySelectorAll('.esp-rmode, .espfw-rrow')).map((x) => x.classList.contains('esp-rmode') ? 'mode' : 'rfw');
        const rrow = sec.querySelector('.espfw-rrow');
        return {text: sec.textContent, fact, blocks, rrow: rrow ? rrow.textContent : '', head: (sec.querySelector('.esp-rmode b') || {}).textContent,
                btns: Array.from(sec.querySelectorAll('button')).map((x) => x.textContent.trim())};
      });
      ok(!/nothing answers/.test(rd.text), W + 'the sheet says "nothing answers": ' + rd.text.slice(0, 300));
      ok(!/Update available/.test(rd.text), W + 'the sheet offers an update: ' + rd.rrow);
      ok(rd.fact.some((x) => /Second radio\s*EFR32: Zigbee router \(EmberZNet\) 8\.0\.3\.0 · 64 children · assumed running/.test(x)),
        W + 'the second radio\'s state: ' + JSON.stringify(rd.fact));
      ok(rd.head === 'Radio mode: Zigbee router (EmberZNet) · 64 children', W + 'the radio mode\'s head: ' + rd.head);
      ok(JSON.stringify(rd.blocks) === '["mode","rfw"]', W + 'the mode first: ' + JSON.stringify(rd.blocks));
      ok(/ZIGMon radio: not running/.test(rd.rrow) && /switches the radio mode/.test(rd.rrow), W + 'the ZIGMon radio row: ' + rd.rrow);
      ok(rd.btns.indexOf('Switch mode…') >= 0 && rd.btns.indexOf('Install…') >= 0, W + 'the sheet\'s buttons: ' + JSON.stringify(rd.btns));
      await shot('sheet-radio', '#esp-sheet .esp-sh-sec[data-sec="radio"]');

      // ---- the radio update dialog, opened from the router's own row: not chosen ----
      await p.evaluate(() => { const b = Array.from(document.querySelectorAll('#esp-sheet .espfw-rrow button')).filter((x) => /Install/.test(x.textContent))[0]; b.click(); });
      await p.waitForSelector('#zmodal-body .espfw-gw', {timeout: 10000});
      const dl0 = await p.evaluate((c) => {
        const r = document.querySelector('#zmodal-body .espfw-gw[data-gw="' + c.ids.r64 + '"]');
        return {checked: r.querySelector('input').checked, text: r.textContent};
      }, cfg);
      ok(!dl0.checked, W + 'the router chosen when opened from its own row');
      ok(/runs Zigbee router \(EmberZNet\) · 64 children — installing ZIGMon radio switches the mode/.test(dl0.text) && !/nothing answers/.test(dl0.text),
        W + 'the router\'s line in the dialog: ' + dl0.text);
      await p.evaluate(() => closeZModal());

      // ---- from Settings: All with an older version chooses the ZIGMon radio gateway only ----
      await p.evaluate(() => espFwUpdateDialog({radio: true}));
      await p.waitForSelector('#zmodal-body .espfw-gw', {timeout: 10000});
      await p.evaluate(() => Array.from(document.querySelectorAll('#zmodal-body .espfw-pick-tools button')).filter((x) => /older/.test(x.textContent))[0].click());
      const dl = await p.evaluate((c) => {
        const one = (k) => { const r = document.querySelector('#zmodal-body .espfw-gw[data-gw="' + c.ids[k] + '"]'); return {checked: r.querySelector('input').checked, text: r.textContent}; };
        return {r64: one('r64'), rstd: one('rstd'), zr: one('zr'), warn: document.querySelector('#zmodal-body .espfw-down').hidden};
      }, cfg);
      ok(!dl.r64.checked && !dl.rstd.checked && dl.zr.checked, W + 'All with an older version chose: ' + JSON.stringify([dl.r64.checked, dl.rstd.checked, dl.zr.checked]));
      ok(/1\.0\.1 → 1\.0\.2/.test(dl.zr.text), W + 'the ZIGMon radio gateway\'s line: ' + dl.zr.text);
      ok(/runs Zigbee router \(EmberZNet\) — installing/.test(dl.rstd.text) && /switches the mode/.test(dl.rstd.text), W + 'the standard router\'s line: ' + dl.rstd.text);
      ok(dl.warn, W + 'a warning without a router chosen');
      // ticked by hand: what installing ZIGMon radio stops is said
      await p.click('#zmodal-body .espfw-gw[data-gw="' + I.r64 + '"] input');
      const wn = await p.evaluate(() => { const w = document.querySelector('#zmodal-body .espfw-down'); return {hidden: w.hidden, text: w.textContent}; });
      ok(!wn.hidden && /another radio mode/.test(wn.text), W + 'no word of the mode it replaces: ' + JSON.stringify(wn));
      await shot('dialog', '#zmodal');
      const wide = await p.evaluate(() => document.documentElement.scrollWidth > window.innerWidth + 1);
      ok(!wide, W + 'the page runs past the screen');
      await p.evaluate(() => closeZModal());
      ok(!errors.length, W + 'page errors: ' + errors.join(' | '));
    } catch (e) {
      ok(false, W + 'threw: ' + String(e).slice(0, 400));
    }
    await ctx.close();
  }
  await b.close();
  console.log(JSON.stringify(out));
})().catch((e) => { out.bad.push('the script: ' + String(e).slice(0, 500)); console.log(JSON.stringify(out)); process.exit(0); });
