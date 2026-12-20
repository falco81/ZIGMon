// The page half of test/esp32_silent_ui.py: the System page's LEDs card (gateway 1.6.4) - silent mode, always or
// between two times, and what stays lit - at a desktop's width and a phone's, screenshots into cfg.shots.
// Prints one JSON line: {bad: [...], said: [...], checked: n}.
const { chromium } = require('playwright');
const fs = require('fs');
const cfg = JSON.parse(process.env.H_CFG);
const out = {bad: [], said: [], checked: 0};
const ok = (cond, what) => { out.checked++; if (!cond) out.bad.push(what); return cond; };
const wait = (ms) => new Promise((r) => setTimeout(r, ms));
fs.mkdirSync(cfg.shots, {recursive: true});
const inCard = (p, fn, arg) => p.evaluate(([src, a]) => {
  const card = Array.from(document.querySelectorAll('.sl-card'))[0];
  return card ? (new Function('card', 'a', src))(card, a) : null;
}, [fn, arg]);
const clickIn = (p, t) => inCard(p, "const b = Array.from(card.querySelectorAll('button')).find((x) => x.textContent.trim() === a); if (b) b.click(); return !!b;", t);

(async () => {
  const b = await chromium.launch();
  for (const vw of [[1440, 1000, 'desktop'], [390, 860, 'phone']]) {
    const ctx = await b.newContext({viewport: {width: vw[0], height: vw[1]}, colorScheme: 'dark'});
    const p = await ctx.newPage();
    const errors = [];
    const posts = [];
    p.on('pageerror', (e) => errors.push(String(e).slice(0, 300)));
    p.on('console', (m) => { if (m.type() === 'error') errors.push(m.text().slice(0, 300)); });
    p.on('request', (r) => { if (r.method() === 'POST' && /\/api\/system\/silent$/.test(r.url())) posts.push(r.postData()); });
    const W = vw[2] + ': ';
    await p.goto(cfg.base + '/');
    await p.evaluate((base) => fetch(base + '/api/system/silent', {method: 'POST', headers: {'Content-Type': 'application/json'},
      body: JSON.stringify({mode: 'window', from: '22:00', to: '07:00', keep_status: false, keep_link: false, keep_rj45: true, keep_brief: true})}), cfg.base);
    await p.goto(cfg.base + '/#/system');
    await p.waitForFunction(() => document.querySelector('.sl-card'), null, {timeout: 15000});
    await wait(300);
    const t = await inCard(p, 'return card.textContent;');
    ok(/LEDs/.test(t) && /Silent mode darkens/.test(t), W + 'the LEDs card says what it is');
    const segs = await inCard(p, "return Array.from(card.querySelectorAll('.tabs.seg button')).map((b) => b.textContent + (b.classList.contains('on') ? '*' : ''));");
    ok(JSON.stringify(segs) === JSON.stringify(['Off', 'Always', 'Scheduled*']), W + 'the three modes, the saved one chosen: ' + JSON.stringify(segs));
    ok(await inCard(p, "return !card.querySelector('.sl-times').hidden && card.querySelectorAll('.sl-times input[type=time]').length === 2;"), W + 'the two times shown with "Scheduled"');
    ok(await inCard(p, "const i = card.querySelectorAll('.sl-times input'); return i[0].value === '22:00' && i[1].value === '07:00';"), W + 'the saved times');
    const keeps = await inCard(p, "return Array.from(card.querySelectorAll('.sl-keep label.switch')).map((l) => l.querySelector('span').textContent + '=' + l.querySelector('input').checked);");
    ok(JSON.stringify(keeps) === JSON.stringify(['Status LEDs=false', 'Link LED=false', 'Ethernet jack LEDs=true', 'Identify and LED tests=true']),
      W + 'what stays lit, as saved, for an SLZB (link and RJ45 LEDs): ' + JSON.stringify(keeps));
    const st1 = await inCard(p, "return card.querySelector('.sl-state').textContent;");
    ok(/Lit now; silent from 22:00 to 07:00: dark except the Ethernet jack LEDs/.test(st1), W + 'the line says when and what: ' + st1);
    await p.screenshot({path: cfg.shots + '/silent-window-' + vw[2] + '.png', fullPage: true});
    await p.evaluate(() => document.querySelector('.sl-card').scrollIntoView());
    await p.screenshot({path: cfg.shots + '/silent-card-' + vw[2] + '.png'});
    ok(await clickIn(p, 'Always'), W + 'Always');
    ok(await inCard(p, "return card.querySelector('.sl-times').hidden;"), W + 'no times with Always');
    ok(/\(not saved\)/.test(await inCard(p, "return card.querySelector('.sl-state').textContent;")), W + 'an unsaved change says so');
    await inCard(p, "const l = Array.from(card.querySelectorAll('.sl-keep label.switch')).find((x) => /Link LED/.test(x.textContent)); l.querySelector('input').click(); return true;");
    ok(await clickIn(p, 'Save'), W + 'Save');
    await p.waitForFunction(() => /Silent all the time/.test((document.querySelector('.sl-state') || {}).textContent || '') &&
      !/not saved/.test(document.querySelector('.sl-state').textContent), null, {timeout: 5000}).catch(() => {});
    const st2 = await inCard(p, "return card.querySelector('.sl-state').textContent;");
    ok(/Silent all the time: dark except the link LED and Ethernet jack LEDs/.test(st2) && !/not saved/.test(st2), W + 'saved: ' + st2);
    const sent = posts.length > 1 ? JSON.parse(posts[posts.length - 1]) : {};
    ok(sent.mode === 'always' && sent.keep_link === true && sent.keep_rj45 === true && sent.keep_status === false && sent.keep_brief === true && !('from' in sent),
      W + 'the request: ' + JSON.stringify(sent));
    ok(await clickIn(p, 'Off'), W + 'Off');
    ok(await inCard(p, "return card.querySelector('.sl-keep').classList.contains('sl-dim');"), W + 'Off: the keep list dimmed');
    await clickIn(p, 'Scheduled');
    await inCard(p, "const i = card.querySelectorAll('.sl-times input'); i[0].value = '23:30'; i[0].dispatchEvent(new Event('input')); return true;");
    await clickIn(p, 'Save');
    await wait(500);
    const sent2 = posts.length > 2 ? JSON.parse(posts[posts.length - 1]) : {};
    ok(sent2.mode === 'window' && sent2.from === '23:30' && sent2.to === '07:00', W + 'a window is saved with its times: ' + JSON.stringify(sent2));
    await p.evaluate(() => document.querySelector('.sl-card').scrollIntoView());
    await p.screenshot({path: cfg.shots + '/silent-saved-' + vw[2] + '.png'});
    const wide = await p.evaluate(() => document.documentElement.scrollWidth - window.innerWidth);
    ok(wide <= 1, W + 'nothing wider than the window (' + wide + ' px)');
    ok(!errors.length, W + 'page errors: ' + errors.join(' | '));
    await ctx.close();
  }
  await b.close();
  console.log(JSON.stringify(out));
})().catch((e) => { out.bad.push('crashed: ' + String(e).slice(0, 400)); console.log(JSON.stringify(out)); });
