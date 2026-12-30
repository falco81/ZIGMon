// The browser half of test/review594_gw_sso.py (esp32/PROTOCOL.md 27): the gateway's own web page opened from ZIGMon
// signed in - the URL lands signed in (on the page asked for), used twice or expired it falls back to the password login
// with a note, the address typed directly asks for the password; ZIGMon's "Web page" buttons (tile and sheet) open a tab
// that lands signed in, and fall back to the plain address with a toast when ZIGMon cannot get a sign-in.
// Prints {bad, said, checked}.
const { chromium } = require('playwright');
const fs = require('fs');
const cfg = JSON.parse(process.env.H_CFG);
const out = {bad: [], said: [], checked: 0};
const ok = (cond, what) => { out.checked++; if (!cond) out.bad.push(what); return cond; };
const wait = (ms) => new Promise((r) => setTimeout(r, ms));
const NOTE = 'The sign-in from ZIGMon expired; log in with the password';
fs.mkdirSync(cfg.shots, {recursive: true});

// what the gateway's page shows: signed in (the app) or the password login, and the address bar
const gwLook = () => ({
  app: !!document.querySelector('#app') && !document.querySelector('#app').hidden,
  login: !!document.querySelector('#gate input[type=password]'),
  note: Array.from(document.querySelectorAll('#gate .banner')).map((b) => b.textContent).join(' | '),
  href: location.href, hash: location.hash,
  nav: (document.querySelector('#nav a.on') || {}).textContent || '',
  cookieSeen: /gws=/.test(document.cookie),
});
async function settle(p) {
  await p.waitForFunction(() => (document.querySelector('#app') && !document.querySelector('#app').hidden)
    || document.querySelector('#gate input[type=password]'), null, {timeout: 20000});
  await wait(300);
  return p.evaluate(gwLook);
}

(async () => {
  const b = await chromium.launch();
  const fresh = async () => {
    const ctx = await b.newContext({viewport: {width: 1280, height: 900}, ignoreHTTPSErrors: true, colorScheme: 'dark'});
    const p = await ctx.newPage();
    p.errors = [];
    p.on('pageerror', (e) => p.errors.push(String(e).slice(0, 300)));
    p.setDefaultTimeout(30000);
    return [ctx, p];
  };
  const shot = async (p, name) => { try { await p.screenshot({path: cfg.shots + '/' + name + '.png'}); } catch (e) { out.said.push('shot ' + name + ': ' + e); } };
  try {
    // 1. the URL from ZIGMon: signed in, the fragment gone at once
    let [ctx, p] = await fresh();
    await p.goto(cfg.url1);
    let s = await settle(p);
    ok(s.app && !s.login, 'url1: not signed in: ' + JSON.stringify(s));
    ok(!/sso/.test(s.href) && s.hash === '#/', 'url1: the address bar still has the token or another page: ' + s.href);
    ok(!s.cookieSeen, 'the session cookie is readable by the page');
    const ck = (await ctx.cookies()).find((c) => c.name === 'gws');
    ok(ck && ck.httpOnly && ck.secure && ck.sameSite === 'Strict', 'the cookie flags as a password login: ' + JSON.stringify(ck));
    ok(!p.errors.length, 'url1: page errors: ' + p.errors.join(' | '));
    await shot(p, 'gw-signed-in');
    await ctx.close();

    // 2. the same URL again: used - the password login says why
    [ctx, p] = await fresh();
    await p.goto(cfg.url1);
    s = await settle(p);
    ok(s.login && !s.app, 'url1 again: not the login: ' + JSON.stringify(s));
    ok(s.note.includes(NOTE), 'url1 again: the note: ' + JSON.stringify(s.note));
    ok(!/sso/.test(s.href), 'url1 again: the token in the address bar: ' + s.href);
    await shot(p, 'gw-used');
    // and the password still works, the note gone
    await p.fill('#gate input[type=password]', 'admin pass 12');
    await p.keyboard.press('Enter');
    await p.waitForFunction(() => !document.querySelector('#app').hidden);
    ok(!(await p.evaluate(() => document.querySelector('#gate'))), 'the password after a used sign-in: still the login');
    await ctx.close();

    // 3. to=: the page asked for
    [ctx, p] = await fresh();
    await p.goto(cfg.url_to);
    s = await settle(p);
    ok(s.app && s.hash === '#/system' && /System/.test(s.nav), 'url_to: not on System: ' + JSON.stringify(s));
    ok(!/sso/.test(s.href), 'url_to: the token in the address bar');
    await ctx.close();

    // 4. the address typed directly: the password, no note
    [ctx, p] = await fresh();
    await p.goto(cfg.gw + '/');
    s = await settle(p);
    ok(s.login && !s.app && !s.note, 'the direct address: ' + JSON.stringify(s));
    await shot(p, 'gw-direct');
    // a made-up token in the fragment does not sign in either
    await p.evaluate((t) => { location.hash = '#sso=' + t; }, 'Q'.repeat(43));   // in the same tab: hashchange
    await p.waitForFunction(() => Array.from(document.querySelectorAll('#gate .banner')).length > 0, null, {timeout: 15000});
    s = await settle(p);
    ok(s.login && s.note.includes(NOTE), 'a made-up token: ' + JSON.stringify(s));
    await ctx.close();

    // 5. a sign-in older than 30 s
    const left = cfg.old_at * 1000 + 31500 - Date.now();
    if (left > 0) await wait(left);
    [ctx, p] = await fresh();
    await p.goto(cfg.url_old);
    s = await settle(p);
    ok(s.login && !s.app && s.note.includes(NOTE), 'expired: ' + JSON.stringify(s));
    await ctx.close();

    // 6. ZIGMon's page: "Web page" on the tile and in the sheet
    const zigmonPage = async () => {
      const [c2, p2] = await fresh();
      await p2.goto(cfg.zigmon + '/');
      await p2.evaluate(async (pw) => fetch('?api=login', {method: 'POST', credentials: 'same-origin',
        headers: {'Content-Type': 'application/json'}, body: JSON.stringify({name: 'owner', password: pw})}), cfg.owner);
      await p2.goto(cfg.zigmon + '/?r=1');
      await p2.waitForFunction(() => window.STATE && STATE.status, null, {timeout: 20000});
      await p2.evaluate(() => { showTab('control'); showControlSection('dev-devices'); });
      await p2.waitForSelector('#esp-host .esp-gwt a.esp-gwt-web', {timeout: 20000});
      return [c2, p2];
    };
    [ctx, p] = await zigmonPage();
    const link = p.locator('#esp-host .esp-gwt a.esp-gwt-web').first();
    // the page's own tooltips take the title over (data-said); the aria-label keeps it
    const title = await link.evaluate((a) => a.getAttribute('data-said') || a.title);
    ok((await link.getAttribute('aria-label')) === title, 'the aria-label: ' + (await link.getAttribute('aria-label')));
    ok(title === 'Open ' + cfg.name + '\u2019s own web page signed in (new tab)', 'the tooltip: ' + title);
    ok((await link.getAttribute('href')) === cfg.gw + '/', 'the link\'s own address stays the plain one');
    let [pop] = await Promise.all([p.waitForEvent('popup'), link.click()]);
    await pop.waitForURL(/^https:\/\/127\.0\.0\.1:\d+\/#\//, {timeout: 20000});
    s = await settle(pop);
    ok(s.app && !s.login && !/sso/.test(s.href), 'the tile\'s Web page: not signed in: ' + JSON.stringify(s));
    ok(await pop.evaluate(() => window.opener === null), 'the gateway\'s tab can reach ZIGMon\'s (opener)');
    await shot(pop, 'zigmon-tile-opened');
    // (5.96.1) the gateway's page keeps where ZIGMon signs it in again after a restart
    const back = await pop.evaluate(() => sessionStorage.getItem('zgw_sso_back'));
    ok(back === cfg.zigmon + '/#esp-sso=' + cfg.gwid, 'the way back to ZIGMon kept for a restart: ' + back);
    await pop.close();
    // ... and ZIGMon, opened there with the page asked for, signs it in again and sends it back to that page
    const [rp] = await Promise.all([p.waitForEvent('framenavigated').then(() => p), p.goto(cfg.zigmon + '/#esp-sso=' + cfg.gwid + '&to=%2Fsystem')]);
    await rp.waitForURL(/^https:\/\/127\.0\.0\.1:\d+\/#\/system/, {timeout: 20000}).catch(() => {});
    s = await settle(rp);
    ok(s.app && !s.login && s.hash === '#/system' && !/sso/.test(s.href), 'after a restart: signed in again, on System: ' + JSON.stringify(s));
    [ctx, p] = await zigmonPage();
    // the sheet's button
    await p.evaluate((id) => { espGwOpen(id); }, cfg.gwid);
    await p.waitForSelector('#esp-sheet a.esp-sh-web', {timeout: 20000});
    [pop] = await Promise.all([p.waitForEvent('popup'), p.click('#esp-sheet a.esp-sh-web')]);
    await pop.waitForURL(/^https:\/\/127\.0\.0\.1:\d+\/#\//, {timeout: 20000});
    s = await settle(pop);
    ok(s.app && !s.login, 'the sheet\'s Web page: not signed in: ' + JSON.stringify(s));
    await pop.close();
    await p.evaluate(() => { if (typeof espSheetClose === 'function') espSheetClose(); });

    ok(!p.errors.length, 'ZIGMon\'s page errors: ' + p.errors.join(' | '));
    await ctx.close();

    // 7. ZIGMon cannot get a sign-in (here: refused): the plain address, and a toast says why (a browser that has no
    // session on the gateway yet: its password page)
    [ctx, p] = await zigmonPage();
    await p.route(/\?api=esp-admin$/, (route) => {
      const body = route.request().postData() || '';
      if (route.request().method() === 'POST' && body.includes('"sso"')) {
        return route.fulfill({status: 403, contentType: 'application/json', body: JSON.stringify({ok: false, error: 'only an administrator pairs and changes the ESP32 gateways'})});
      }
      return route.continue();
    });
    [pop] = await Promise.all([p.waitForEvent('popup'), p.locator('#esp-host .esp-gwt a.esp-gwt-web').first().click()]);
    await pop.waitForURL(cfg.gw + '/', {timeout: 20000});
    s = await settle(pop);
    ok(s.login && !s.app && !s.note, 'the fallback: the plain password page: ' + JSON.stringify(s));
    const toast = await p.evaluate(() => { const t = document.getElementById('toast'); return t ? t.textContent + '|' + t.className : ''; });
    ok(/its web page asks for its password/.test(toast) && /only an administrator/.test(toast) && /bad/.test(toast), 'the toast: ' + toast);
    await shot(p, 'zigmon-fallback-toast');
    await pop.close();
    ok(!p.errors.length, 'ZIGMon\'s page errors: ' + p.errors.join(' | '));
    await ctx.close();
  } catch (e) {
    out.bad.push('the script: ' + String(e && e.stack || e).slice(0, 800));
  }
  await b.close();
  console.log(JSON.stringify(out));
})();
