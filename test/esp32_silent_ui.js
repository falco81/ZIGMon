// The page half of test/esp32_silent_ui.py: the LEDs page (the led module's, gateway 1.6.4) - silent mode, always or
// scheduled, what stays lit, and on the SLZB the Ethernet jack's LEDs - at a desktop's width and a phone's; the System
// page has no LED switch any more. cfg.mode: "slzb" or "app" (a plain ESP32-S3). One JSON line: {bad, said, checked}.
const { chromium } = require('playwright');
const fs = require('fs');
const cfg = JSON.parse(process.env.H_CFG);
const SLZB = cfg.mode === 'slzb';
const out = {bad: [], said: [], checked: 0};
const ok = (cond, what) => { out.checked++; if (!cond) out.bad.push(what); return cond; };
const wait = (ms) => new Promise((r) => setTimeout(r, ms));
fs.mkdirSync(cfg.shots, {recursive: true});
const inCard = (p, fn, arg) => p.evaluate(([src, a]) => {
  const card = document.querySelector('.sl-card');
  return card ? (new Function('card', 'a', src))(card, a) : null;
}, [fn, arg]);
const clickIn = (p, t) => inCard(p, "const b = Array.from(card.querySelectorAll('button')).find((x) => x.textContent.trim() === a); if (b) b.click(); return !!b;", t);
const stateText = (p) => inCard(p, "return card.querySelector('.sl-state').textContent;");

(async () => {
  const b = await chromium.launch();
  for (const vw of [[1440, 1000, 'desktop'], [390, 860, 'phone']]) {
    const ctx = await b.newContext({viewport: {width: vw[0], height: vw[1]}, colorScheme: 'dark'});
    const p = await ctx.newPage();
    const errors = [];
    const posts = [];
    p.on('pageerror', (e) => errors.push(String(e).slice(0, 300)));
    p.on('console', (m) => { if (m.type() === 'error') errors.push(m.text().slice(0, 300)); });
    p.on('request', (r) => { if (r.method() === 'POST' && /\/api\/system\/(silent|board)$/.test(r.url())) posts.push([r.url().split('/').pop(), r.postData()]); });
    const W = cfg.mode + ' ' + vw[2] + ': ';
    await p.goto(cfg.base + '/', {waitUntil: 'domcontentloaded'});
    await p.evaluate((base) => fetch(base + '/api/system/silent', {method: 'POST', headers: {'Content-Type': 'application/json'},
      body: JSON.stringify({mode: 'window', from: '22:00', to: '07:00', keep_status: false, keep_link: false, keep_rj45: true, keep_brief: true})}), cfg.base);
    posts.length = 0;
    // (1.7.3) Identify on the overview: a toggle - on until pressed again, 4 min at most
    const idPosts = [];
    p.on('request', (r) => { if (r.method() === 'POST' && /\/api\/system\/identify$/.test(r.url())) idPosts.push(JSON.parse(r.postData() || '{}').seconds); });
    await p.evaluate(() => { location.hash = '#/'; });
    await p.waitForSelector('#topRight button.ident', {timeout: 15000});
    ok(/^Identify$/.test((await p.textContent('#topRight button.ident')).trim()), W + 'Identify at the top of the overview');
    await p.waitForFunction(() => { const x = document.querySelector('#topRight button.ident'); if (x) x.click(); return !!x; }, null, {timeout: 15000});   // the overview redraws itself now and then
    await p.waitForFunction(() => document.querySelector('#topRight button.ident.on'), null, {timeout: 8000});
    const idOn = (await p.textContent('#topRight button.ident')).trim();
    ok(/^Identifying [34]:\d\d$/.test(idOn) && JSON.stringify(idPosts) === '[240]', W + 'pressed: blinks for 4 min at most: ' + idOn + ' ' + JSON.stringify(idPosts));
    await p.screenshot({path: cfg.shots + '/' + cfg.mode + '-' + vw[2] + '-identify.png'});
    // drawn again (a page fetched anew): still running, from the gateway's identify_left
    await p.evaluate(() => { location.hash = '#/wifi'; });
    await p.waitForFunction(() => !document.querySelector('#topRight button.ident'), null, {timeout: 15000});
    await p.evaluate(() => { location.hash = '#/'; });
    await p.waitForSelector('#topRight button.ident.on', {timeout: 15000});
    await p.waitForFunction(() => { const x = document.querySelector('#topRight button.ident'); if (x) x.click(); return !!x; }, null, {timeout: 15000});   // the overview redraws itself now and then
    await p.waitForFunction(() => document.querySelector('#topRight button.ident:not(.on)'), null, {timeout: 20000});
    ok(JSON.stringify(idPosts) === '[240,0]', W + 'pressed again: stopped (seconds 0): ' + JSON.stringify(idPosts));
    // the System page: no LED settings left there
    await p.goto(cfg.base + '/#/system', {waitUntil: 'domcontentloaded'});
    await p.waitForFunction(() => /Admin password/.test(document.body.textContent), null, {timeout: 15000});
    await wait(300);
    const sys = await p.evaluate(() => ({silent: !!document.querySelector('.sl-card'), rj45: Array.from(document.querySelectorAll('.board-card label.switch')).some((l) => /RJ45/.test(l.textContent))}));
    ok(!sys.silent && !sys.rj45, W + 'no silent mode and no RJ45 switch on the System page: ' + JSON.stringify(sys));
    // the menu says LEDs
    const nav = await p.evaluate(() => Array.from(document.querySelectorAll('.nav a')).map((a) => a.textContent.trim()));
    if (vw[2] === 'desktop') ok(nav.includes('LEDs') && !nav.includes('Status LED'), W + 'the menu names the page LEDs: ' + JSON.stringify(nav.filter((x) => /LED/.test(x))));
    await p.goto(cfg.base + '/#/m/led', {waitUntil: 'domcontentloaded'});
    await p.waitForFunction(() => document.querySelector('.sl-card'), null, {timeout: 15000});
    await wait(400);
    ok((await p.evaluate(() => document.querySelector('#title').textContent)) === 'LEDs', W + 'the page title is LEDs');
    const t = await inCard(p, 'return card.textContent;');
    ok(/Silent mode/.test(t) && /Darkens the gateway/.test(t), W + 'the silent mode card says what it is');
    const segs = await inCard(p, "return Array.from(card.querySelectorAll('.tabs.seg:not(.sl-pol-seg) button')).map((b) => b.textContent + (b.classList.contains('on') ? '*' : ''));");
    ok(JSON.stringify(segs) === JSON.stringify(['Off', 'Always', 'Scheduled*']), W + 'the three modes, the saved one chosen: ' + JSON.stringify(segs));
    ok(await inCard(p, "return !card.querySelector('.sl-times').hidden && card.querySelectorAll('.sl-times input[type=time]').length === 2;"), W + 'the two times shown with "Scheduled"');
    const keeps = await inCard(p, "return Array.from(card.querySelectorAll('.sl-keep label.switch')).map((l) => l.querySelector('span').textContent + '=' + l.querySelector('input').checked);");
    const want = SLZB ? ['Status LEDs=false', 'Link LED=false', 'Ethernet jack LEDs=true', 'LED tests=true']
      : ['Status LEDs=false', 'LED tests=true'];
    ok(JSON.stringify(keeps) === JSON.stringify(want), W + 'what stays lit - only the LEDs this board has: ' + JSON.stringify(keeps));
    const st1 = await stateText(p);
    ok(SLZB ? /Lit now; silent from 22:00 to 07:00: dark except the Ethernet jack LEDs/.test(st1) : /Lit now; silent from 22:00 to 07:00: every LED dark/.test(st1), W + 'the line says when and what: ' + st1);
    // the Ethernet jack's LEDs: a card of their own on the SLZB, none on a plain board
    const jack = await p.evaluate(() => { const c = Array.from(document.querySelectorAll('.jack-led')).find((x) => /Ethernet jack LEDs/.test(x.textContent)); return c ? {on: c.querySelector('input.toggle').checked, sub: c.querySelector('.ent-sub').textContent} : null; });
    ok(SLZB ? jack && jack.on && /On: link and activity/.test(jack.sub) : jack === null, W + 'the Ethernet jack LEDs card: ' + JSON.stringify(jack));
    // the module's own LED cards are still below
    const below = await p.evaluate(() => document.body.textContent);
    ok(SLZB ? /LED1/.test(below) && /LED2/.test(below) : /RGB \(WS2812\)/.test(below), W + 'the module\'s LEDs below');
    await p.screenshot({path: cfg.shots + '/leds-' + cfg.mode + '-' + vw[2] + '.png', fullPage: true});
    ok(await clickIn(p, 'Always'), W + 'Always');
    ok(await inCard(p, "return card.querySelector('.sl-times').hidden;"), W + 'no times with Always');
    ok(/\(not saved\)/.test(await stateText(p)), W + 'an unsaved change says so');
    if (SLZB) await inCard(p, "const l = Array.from(card.querySelectorAll('.sl-keep label.switch')).find((x) => /Link LED/.test(x.textContent)); l.querySelector('input').click(); return true;");
    ok(await clickIn(p, 'Save'), W + 'Save');
    await p.waitForFunction(() => /Silent all the time/.test((document.querySelector('.sl-state') || {}).textContent || '') &&
      !/not saved/.test(document.querySelector('.sl-state').textContent), null, {timeout: 5000}).catch(() => {});
    const st2 = await stateText(p);
    ok(SLZB ? /Silent all the time: dark except the link LED and Ethernet jack LEDs/.test(st2) : /Silent all the time: every LED dark/.test(st2), W + 'saved: ' + st2);
    const sent = JSON.parse((posts.filter((x) => x[0] === 'silent').pop() || [0, '{}'])[1]);
    ok(sent.mode === 'always' && sent.keep_link === (SLZB ? true : undefined) && sent.keep_status === false && sent.keep_brief === true && !('from' in sent),
      W + 'the request: ' + JSON.stringify(sent));
    if (SLZB) {
      // silent now, the jack kept: still lit; switched off: off
      const sub2 = await p.evaluate(() => Array.from(document.querySelectorAll('.jack-led')).find((x) => /Ethernet jack LEDs/.test(x.textContent)).querySelector('.ent-sub').textContent);
      ok(/On: link and activity/.test(sub2), W + 'kept lit while silent: ' + sub2);
      await p.evaluate(() => Array.from(document.querySelectorAll('.jack-led')).find((x) => /Ethernet jack LEDs/.test(x.textContent)).querySelector('input.toggle').click());
      await wait(500);
      const bp = posts.filter((x) => x[0] === 'board').pop();
      ok(bp && JSON.parse(bp[1]).rj45_leds === false && Object.keys(JSON.parse(bp[1])).length === 1, W + 'the jack LEDs off: only that is sent: ' + (bp && bp[1]));
      await p.evaluate(() => Array.from(document.querySelectorAll('.jack-led')).find((x) => /Ethernet jack LEDs/.test(x.textContent)).querySelector('input.toggle').click());
      await wait(400);
    }
    // (1.7.2) each board LED's polarity: rows on the SLZB, none on a plain ESP32-S3; a click sends only that LED's level
    const pol = await inCard(p, "return Array.from(card.querySelectorAll('.sl-pol-seg')).map((x) => x.dataset.led + '=' + x.querySelector('.on').textContent);");
    ok(SLZB ? JSON.stringify(pol) === JSON.stringify(['led1=HIGH', 'led2=HIGH', 'rj45=LOW']) : pol.length === 0, W + 'the LEDs\' polarity: ' + JSON.stringify(pol));
    if (SLZB) {
      await inCard(p, "Array.from(card.querySelector('.sl-pol-seg[data-led=\"led1\"]').children).find((x) => x.textContent === 'LOW').click(); return true;");
      await wait(500);
      const pp = JSON.parse((posts.filter((x) => x[0] === 'silent').pop() || [0, '{}'])[1]);
      ok(pp.led === 'led1' && pp.lit_at === 'low' && Object.keys(pp).length === 2, W + 'LED1 to LOW: ' + JSON.stringify(pp));
      const again = await (await p.request.get(cfg.base + '/api/system/silent')).json().catch(() => ({}));
      ok(((again.leds || {}).polarity || []).find((x) => x.key === 'led1').lit_at === 'low', W + 'LED1 not kept at LOW');
      ok(/set here/.test(await inCard(p, "return card.querySelector('.sl-pol-row').textContent;")), W + 'LED1 not said as set here');
      await p.evaluate(() => document.querySelector('.sl-pol').scrollIntoView());
      await p.screenshot({path: cfg.shots + '/leds-' + cfg.mode + '-polarity-' + vw[2] + '.png'});
      await inCard(p, "Array.from(card.querySelector('.sl-pol-seg[data-led=\"led1\"]').children).find((x) => x.textContent === 'HIGH').click(); return true;");
      await wait(400);
    }
    await clickIn(p, 'Scheduled');
    await inCard(p, "const i = card.querySelectorAll('.sl-times input'); i[0].value = '23:30'; i[0].dispatchEvent(new Event('input')); return true;");
    await clickIn(p, 'Save');
    await wait(500);
    const sent2 = JSON.parse((posts.filter((x) => x[0] === 'silent').pop() || [0, '{}'])[1]);
    ok(sent2.mode === 'window' && sent2.from === '23:30' && sent2.to === '07:00', W + 'a schedule is saved with its times: ' + JSON.stringify(sent2));
    await p.evaluate(() => document.querySelector('.sl-card').scrollIntoView());
    await p.screenshot({path: cfg.shots + '/leds-' + cfg.mode + '-saved-' + vw[2] + '.png'});
    const wide = await p.evaluate(() => document.documentElement.scrollWidth - window.innerWidth);
    ok(wide <= 1, W + 'nothing wider than the window (' + wide + ' px)');
    ok(!errors.length, W + 'page errors: ' + errors.join(' | '));
    await ctx.close();
  }
  await b.close();
  console.log(JSON.stringify(out));
})().catch((e) => { out.bad.push('crashed: ' + String(e).slice(0, 400)); console.log(JSON.stringify(out)); });
