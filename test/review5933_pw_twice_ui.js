// The page half of test/review5933_pw_twice_ui.py: ZIGMon's popups that set a password want it twice. One JSON line.
const { chromium } = require('playwright');
const cfg = JSON.parse(process.env.H_CFG);
const out = {bad: [], checked: 0};
const ok = (cond, what) => { out.checked++; if (!cond) out.bad.push(what); return cond; };
const wait = (ms) => new Promise((r) => setTimeout(r, ms));
(async () => {
  const b = await chromium.launch();
  const ctx = await b.newContext({viewport: {width: 1280, height: 900}});
  const p = await ctx.newPage();
  const errors = [], posts = [];
  p.on('pageerror', (e) => errors.push(String(e).slice(0, 300)));
  p.on('request', (r) => {
    if (r.method() !== 'POST') return;
    const m = /[?&]api=(accounts-do|password)(&|$)/.exec(r.url());
    if (m) posts.push([m[1], JSON.parse(r.postData() || '{}')]);
  });
  p.setDefaultTimeout(15000);
  try {
    await p.goto(cfg.base + '/');
    await p.evaluate(async () => fetch('?api=login', {method: 'POST', credentials: 'same-origin', headers: {'Content-Type': 'application/json'},
      body: JSON.stringify({name: 'owner', password: 'owner pass 12'})}));
    await p.goto(cfg.base + '/');
    await p.waitForFunction(() => window.STATE && STATE.status, null, {timeout: 20000});
    const state = () => p.evaluate(() => {
      const b = document.querySelector('#zmodal-foot .btn.primary');
      return {open: !!document.querySelector('#zmodal-body .pw-b'), dis: b ? b.disabled : null,
        hint: (document.querySelector('#zmodal-body .pw-said') || {}).textContent || ''};
    });
    // an account's new password
    await p.evaluate(() => accountPassword({name: 'vera', kind: 'password'}));
    await p.waitForSelector('#zmodal-body .pw-b');
    await p.fill('#zmodal-body .pw-a', 'vera newpass 99');
    let s = await state();
    ok(s.open && s.dis === true, 'an account\'s password: one box only - the button disabled: ' + JSON.stringify(s));
    await p.fill('#zmodal-body .pw-b', 'vera newpass 98');
    s = await state();
    ok(s.dis === true && /differ/.test(s.hint), 'two different: disabled, said so: ' + JSON.stringify(s));
    await p.click('#zmodal-foot .btn.primary', {force: true}).catch(() => {});
    await wait(300);
    ok(!posts.length, 'nothing posted while they differ: ' + JSON.stringify(posts));
    await p.fill('#zmodal-body .pw-b', 'vera newpass 99');
    s = await state();
    ok(s.dis === false && /match/.test(s.hint), 'the same twice: enabled: ' + JSON.stringify(s));
    await p.click('#zmodal-foot .btn.primary');
    for (let i = 0; i < 40 && !posts.length; i++) await wait(100);
    ok(posts.length === 1 && posts[0][0] === 'accounts-do' && posts[0][1].action === 'password' && posts[0][1].name === 'vera'
       && posts[0][1].password === 'vera newpass 99', 'posted as always: ' + JSON.stringify(posts));
    await wait(600);
    // your own password
    await p.evaluate(() => { if (typeof closeZModal === 'function') closeZModal(); passwordChange(false); });
    await p.waitForSelector('#zmodal-body .pw-b');
    await p.fill('#zmodal-body input[autocomplete=current-password]', 'owner pass 12');
    await p.fill('#zmodal-body .pw-a', 'owner newpass 1');
    await p.fill('#zmodal-body .pw-b', 'owner newpass 2');
    s = await state();
    ok(s.dis === true && /differ/.test(s.hint), 'your own: two different, disabled: ' + JSON.stringify(s));
    await p.evaluate(() => closeZModal());
    // a new account: refused while they differ
    const n = posts.length;
    const opened = await p.evaluate(() => { const b = Array.from(document.querySelectorAll('button')).find((x) => /New account|Add an account|Add account/i.test(x.textContent)); if (b) { b.click(); return true; } return false; });
    if (opened) {
      await p.waitForSelector('#zmodal-body .pw-b');
      const nm = await p.$('#zmodal-body input[type=text]');
      if (nm) await nm.fill('zora');
      await p.fill('#zmodal-body .pw-a', 'zora secret 77');
      await p.fill('#zmodal-body .pw-b', 'zora secret 78');
      await p.click('#zmodal-foot .btn.primary');
      await wait(400);
      ok(posts.length === n && /differ/.test((await state()).hint), 'a new account: refused while the two differ');
      await p.evaluate(() => closeZModal());
    }
    ok(!errors.length, 'page errors: ' + JSON.stringify(errors));
  } catch (e) {
    out.bad.push('the run: ' + String(e).slice(0, 400));
  }
  await b.close();
  console.log(JSON.stringify(out));
})();
