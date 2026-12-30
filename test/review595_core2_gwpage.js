// The page half of test/review595_core2_gwpage.py: the Core2's Screen module page on the gateway's own web page
// (esp32/tests/webmock.py "core2"), in the Pirate Audio HAT's style: ZIGMon's screens it got (rev, how many, taps), its
// pages as 320 x 240 thumbnails shown or hidden by their switch and reordered by the arrows, the "ZIGMon screens" switch
// that adds or drops "zigmon" from its pages; every change saved; the other settings in the plain form. A desktop and a
// phone. Prints {bad, checked}.
const { chromium } = require('playwright');
const fs = require('fs');
const cfg = JSON.parse(process.env.H_CFG);
const out = {bad: [], checked: 0};
const ok = (cond, what) => { out.checked++; if (!cond) out.bad.push(what); return cond; };
const wait = (ms) => new Promise((r) => setTimeout(r, ms));
fs.mkdirSync(cfg.shots, {recursive: true});
const look = () => ({
  scr: [...document.querySelectorAll('.pa-set .pa-scr')].map((t) => t.dataset.kind + (t.classList.contains('on') ? '+' : '-')),
  shots: [...document.querySelectorAll('.pa-set .pa-scr canvas')].map((c) => [c.width, c.height]),
  zsw: (document.querySelector('.pa-set input[data-key="zigmon_on"]') || {}).checked,
  status: (document.querySelector('.c2-scrs') || {}).innerText || '', card: [...document.querySelectorAll('.card h2')].map((x) => x.innerText).join(' | '),
  saved: (document.querySelector('.pa-saved') || {}).textContent || '',
  form: [...document.querySelectorAll('.pa-set form [name], .pa-set form input, .pa-set form select')].map((i) => i.name || i.dataset.key || i.type),
  wide: document.documentElement.scrollWidth > window.innerWidth + 1,
  // (screen 1.4.0) the screen lock's card
  lock: (() => {
    const c = document.querySelector('.pa-set .c2-lock');
    if (!c) return null;
    const sw = c.querySelector('input[data-key="pin_lock"]'), rm = c.querySelector('button[data-act="pin_remove"]');
    return {text: c.innerText, badge: ((c.querySelector('h2 .badge') || {}).textContent) || '', sw: sw ? sw.checked : null,
            swOff: sw ? sw.disabled : null, rmOff: rm ? rm.disabled : null, digits: /\b\d{4,8}\b/.test(c.innerText.replace(/\d+ s more/, ''))};
  })(),
  formPin: !!document.querySelector('.pa-set form [name="pin_lock"], .pa-set form input[data-key="pin_lock"]'),
});
(async () => {
  const b = await chromium.launch();
  for (const vw of [[1440, 1000, 'desktop'], [390, 844, 'phone']]) {
    const ctx = await b.newContext({viewport: {width: vw[0], height: vw[1]}, deviceScaleFactor: 2});
    const p = await ctx.newPage();
    const errors = [], saves = [];
    p.on('pageerror', (e) => errors.push(String(e).slice(0, 300)));
    const removes = [];
    p.on('request', (r) => { if (r.method() === 'POST' && /\/api\/m\/screen\/settings$/.test(r.url())) saves.push(JSON.parse(r.postData() || '{}')); });
    p.on('request', (r) => { if (r.method() === 'POST' && /\/api\/m\/screen\/x\/pin_remove$/.test(r.url())) removes.push(r.postData() || ''); });
    p.setDefaultTimeout(20000);
    const W = vw[2] + ': ';
    try {
      await p.goto(cfg.base + '/', {waitUntil: 'domcontentloaded'});
      await p.evaluate(() => { location.hash = '#/m/screen'; });
      await p.waitForSelector('.pa-set .pa-scr', {timeout: 20000});
      await p.waitForSelector('.c2-scrs', {timeout: 20000});
      let s = await p.evaluate(look);
      ok(s.scr.join(',') === 'home+,deck+,zigmon+,audio+,gateway+', W + 'five pages, all shown, in order: ' + s.scr);
      ok(s.shots.length === 5 && s.shots.every((x) => x[0] === 160 && x[1] === 120), W + 'their pictures 320 x 240 (half): ' + JSON.stringify(s.shots));
      ok(s.zsw === true, W + 'the ZIGMon screens switch on');
      ok(/Living room/.test(s.status) && /Power/.test(s.status) && /From ZIGMon/.test(s.card), W + 'ZIGMon\'s screens it got: ' + s.status + ' / ' + s.card);
      ok(s.form.length >= 4, W + 'the other settings in the form: ' + JSON.stringify(s.form));
      ok(!s.wide, W + 'nothing wider than the window');
      await p.screenshot({path: cfg.shots + '/core2-' + vw[2] + '-screen.png', fullPage: true});
      // the ZIGMon screens off: "zigmon" dropped from the pages, saved
      await p.click('.pa-set label.switch:has(input[data-key="zigmon_on"])');
      await p.waitForFunction(() => /Saved/.test((document.querySelector('.pa-saved') || {}).textContent || ''), null, {timeout: 5000});
      s = await p.evaluate(look);
      ok(saves.length && saves[saves.length - 1].screens === 'home,deck,audio,gateway', W + 'off: saved without zigmon: ' + JSON.stringify(saves));
      ok(s.scr.join(',') === 'home+,deck+,audio+,gateway+,zigmon-', W + 'its thumbnail hidden: ' + s.scr);
      // on again: back after the deck
      await p.click('.pa-set label.switch:has(input[data-key="zigmon_on"])');
      await p.waitForFunction((n) => (document.querySelector('.pa-saved') || {}).textContent === 'Saved', saves.length, {timeout: 5000});
      await wait(600);
      ok(saves[saves.length - 1].screens === 'home,deck,zigmon,audio,gateway', W + 'on: back after the deck: ' + JSON.stringify(saves[saves.length - 1]));
      // a thumbnail's own switch and arrow: the gateway page hidden, the audio page moved earlier
      await p.click('.pa-set .pa-scr[data-kind="gateway"] label.pa-tg');
      await wait(700);
      await p.click('.pa-set .pa-scr[data-kind="audio"] .pa-mv:not(.pa-mv-r)');
      await wait(900);
      s = await p.evaluate(look);
      ok(saves[saves.length - 1].screens === 'home,deck,audio,zigmon', W + 'hidden and moved, saved: ' + JSON.stringify(saves[saves.length - 1]));
      ok(s.zsw === true && s.scr.join(',') === 'home+,deck+,audio+,zigmon+,gateway-', W + 'drawn so: ' + s.scr);
      // (screen 1.4.0) the screen lock: shown, switched off and on, a forgotten PIN removed (the PIN itself never shown)
      if (vw[2] === 'desktop') {
        await p.waitForSelector('.pa-set .c2-lock input[data-key="pin_lock"]', {timeout: 10000});
        s = await p.evaluate(look);
        ok(s.lock && /Screen lock/.test(s.lock.text) && s.lock.badge === 'locked now', W + 'the lock card, locked now: ' + JSON.stringify(s.lock));
        ok(s.lock && s.lock.sw === true && s.lock.swOff === false && s.lock.rmOff === false, W + 'its switch on, Remove PIN offered: ' + JSON.stringify(s.lock));
        ok(s.lock && /set/.test(s.lock.text) && /Wrong tries in a row\s*2/.test(s.lock.text) && !s.lock.digits, W + 'PIN set, 2 wrong tries, no PIN shown: ' + JSON.stringify(s.lock));
        ok(!s.formPin, W + 'the switch not twice (not in the plain form too)');
        let n = saves.length;
        await p.click('.pa-set .c2-lock label.switch');
        await p.waitForFunction(() => /\boff\b/.test(((document.querySelector('.c2-lock h2 .badge') || {}).textContent) || ''), null, {timeout: 5000});
        ok(saves.length === n + 1 && saves[n].pin_lock === false && Object.keys(saves[n]).length === 1, W + 'off: posted pin_lock false: ' + JSON.stringify(saves.slice(n)));
        n = saves.length;
        await p.click('.pa-set .c2-lock label.switch');
        await p.waitForFunction(() => /locked now/.test(((document.querySelector('.c2-lock h2 .badge') || {}).textContent) || ''), null, {timeout: 5000});
        ok(saves.length === n + 1 && saves[n].pin_lock === true, W + 'on again: posted pin_lock true: ' + JSON.stringify(saves.slice(n)));
        // Remove PIN: asked first, cancelled = nothing posted
        await p.click('.pa-set .c2-lock button[data-act="pin_remove"]');
        await p.waitForSelector('#sheet .actions button.danger', {timeout: 5000});
        await p.click('#sheet .actions button:not(.danger)');
        await wait(400);
        ok(removes.length === 0, W + 'cancelled: no removal posted');
        await p.click('.pa-set .c2-lock button[data-act="pin_remove"]');
        await p.waitForSelector('#sheet .actions button.danger', {timeout: 5000});
        await p.click('#sheet .actions button.danger');
        await p.waitForFunction(() => /not set/.test(((document.querySelector('.c2-lock') || {}).innerText) || ''), null, {timeout: 5000});
        s = await p.evaluate(look);
        ok(removes.length === 1, W + 'Remove PIN posted once: ' + removes.length);
        ok(s.lock && s.lock.badge === 'off' && s.lock.sw === false && s.lock.swOff === true && s.lock.rmOff === true,
          W + 'removed: off, the switch and Remove PIN unavailable: ' + JSON.stringify(s.lock));
        ok(s.lock && /Set a PIN on the display first/.test(s.lock.text), W + 'says where a PIN is set: ' + JSON.stringify(s.lock));
        await p.screenshot({path: cfg.shots + '/core2-' + vw[2] + '-lock.png', fullPage: true});
      } else {
        await p.waitForSelector('.pa-set .c2-lock', {timeout: 10000});
        await wait(500);
        s = await p.evaluate(look);
        ok(s.lock && /not set/.test(s.lock.text) && s.lock.swOff === true && !s.wide, W + 'the lock card on a phone, after the removal: ' + JSON.stringify(s.lock));
      }
      // back as it was for the next viewport
      await p.evaluate(() => fetch('/api/m/screen/settings', {method: 'POST', headers: {'Content-Type': 'application/json'}, credentials: 'same-origin',
        body: JSON.stringify({screens: 'home,deck,zigmon,audio,gateway'})}));
      ok(!errors.length, W + 'no page errors: ' + JSON.stringify(errors));
    } catch (e) {
      try { await p.screenshot({path: cfg.shots + '/core2-' + vw[2] + '-fail.png'}); } catch (e2) { /* */ }
      out.bad.push(W + String(e).slice(0, 400) + (errors.length ? ' - page errors: ' + JSON.stringify(errors) : ''));
    }
    await ctx.close();
  }
  await b.close();
  console.log(JSON.stringify(out));
})();
