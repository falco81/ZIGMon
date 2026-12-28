// The page half of test/review5933_pi_users_ui.py: the Pi's System -> SSH and users (gateway 1.15.3) - one Users card
// with a compact row per user, a filter, the edit sheet, and every new password typed twice. Desktop and phone;
// screenshots into cfg.shots. One JSON line: {bad, checked, posts}.
const { chromium } = require('playwright');
const fs = require('fs');
const cfg = JSON.parse(process.env.H_CFG);
const out = {bad: [], checked: 0, posts: []};
const ok = (cond, what) => { out.checked++; if (!cond) out.bad.push(what); return cond; };
const wait = (ms) => new Promise((r) => setTimeout(r, ms));
fs.mkdirSync(cfg.shots, {recursive: true});

async function admin(p) {   // the gateway's admin password asked by every change
  await p.waitForSelector('#sheet:not([hidden]) input[autocomplete=current-password]', {timeout: 10000});
  await p.fill('#sheet input[autocomplete=current-password]', cfg.password);
  await p.click('#sheet button[type=submit]');
}

(async () => {
  const b = await chromium.launch();
  for (const vw of [[1440, 1000, 'desktop'], [390, 860, 'phone']]) {
    const ctx = await b.newContext({viewport: {width: vw[0], height: vw[1]}, ignoreHTTPSErrors: true, colorScheme: 'dark'});
    const p = await ctx.newPage();
    const W = vw[2] + ': ', errors = [];
    p.on('pageerror', (e) => errors.push(String(e).slice(0, 300)));
    p.on('request', (r) => {
      if (r.method() === 'POST' && /\/api\/system\/ssh$/.test(r.url())) out.posts.push(JSON.parse(r.postData() || '{}'));
    });
    p.setDefaultTimeout(20000);
    try {
      await p.goto(cfg.base + '/', {waitUntil: 'domcontentloaded'});
      await p.waitForSelector('input[type=password]');
      await p.fill('input[type=password]', cfg.password);
      await p.keyboard.press('Enter');
      await p.waitForFunction(() => !document.querySelector('input[type=password]'), null, {timeout: 20000});
      await p.evaluate(() => { location.hash = '#/system'; });
      await p.waitForSelector('.pu-card .pu-row', {timeout: 30000});
      const s = await p.evaluate((names) => ({
        rows: Array.from(document.querySelectorAll('.pu-card .pu-row')).map((r) => r.dataset.user),
        userCards: Array.from(document.querySelectorAll('.card h2')).filter((h) => names.includes(h.textContent.trim())).length,
        filter: !!document.querySelector('.pu-card .qs input[type=search]'),
        rootPair: document.querySelectorAll('.card:has(button[data-act=root-password]) .pw-a').length,
        wide: document.documentElement.scrollWidth > window.innerWidth + 1,
      }), cfg.names);
      ok(s.rows.length === 11 && s.rows.includes('eva') && s.rows.includes('admin'), W + 'eleven rows in one Users card: ' + JSON.stringify(s.rows));
      ok(s.userCards === 0, W + 'no card per user: ' + s.userCards);
      ok(s.filter, W + 'the filter (the shared search box) with more than six users');
      ok(s.rootPair >= 1, W + 'root\'s password as a pair');
      ok(!s.wide, W + 'nothing wider than the window');
      await p.screenshot({path: cfg.shots + '/users-' + vw[2] + '.png', fullPage: true});
      // the filter
      await p.fill('.pu-card .qs input[type=search]', 'eva');
      await wait(200);
      const fr = await p.evaluate(() => Array.from(document.querySelectorAll('.pu-card .pu-row')).map((r) => r.dataset.user));
      ok(fr.length === 1 && fr[0] === 'eva', W + 'the filter narrows to eva: ' + JSON.stringify(fr));
      if (vw[2] !== 'desktop') { await ctx.close(); continue; }
      // Edit: the sheet; a mismatched repeat keeps Set disabled, the same pair sends
      await p.click('.pu-row[data-user=eva] button[data-act=user-edit]');
      await p.waitForSelector('#sheet:not([hidden]) .pw-pair');
      ok(await p.evaluate(() => /SSH keys/i.test(document.querySelector('#sheet').innerText)), W + 'the sheet holds the keys');
      await p.fill('#sheet .pw-a', 'eva secret 123');
      await p.fill('#sheet .pw-b', 'eva secret 124');
      const dis = await p.evaluate(() => [document.querySelector('#sheet button[data-act=user-password]').disabled, document.querySelector('#sheet .pw-hint').textContent]);
      ok(dis[0] === true && /differ/.test(dis[1]), W + 'two different passwords: Set disabled, said so: ' + JSON.stringify(dis));
      const before = out.posts.length;
      await p.click('#sheet button[data-act=user-password]', {force: true}).catch(() => {});
      await wait(400);
      ok(out.posts.length === before && !(await p.$('#sheet input[autocomplete=current-password]')), W + 'nothing sent while they differ');
      await p.fill('#sheet .pw-b', 'eva secret 123');
      ok(await p.evaluate(() => !document.querySelector('#sheet button[data-act=user-password]').disabled), W + 'the same twice: Set enabled');
      await p.click('#sheet button[data-act=user-password]');
      await admin(p);
      await p.waitForFunction((n) => true, null);
      for (let i = 0; i < 60 && !out.posts.some((x) => x.action === 'user-password'); i++) await wait(250);
      await wait(800);
      if (await p.$('#sheet:not([hidden])')) await p.keyboard.press('Escape');
      // root's password: twice too
      await p.waitForSelector('.card button[data-act=root-password]');
      await p.fill('.card:has(button[data-act=root-password]) .pw-a', 'root secret 456');
      await p.fill('.card:has(button[data-act=root-password]) .pw-b', 'root secret 457');
      ok(await p.evaluate(() => document.querySelector('.card button[data-act=root-password]').disabled), W + 'root: different twice, Set disabled');
      await p.fill('.card:has(button[data-act=root-password]) .pw-b', 'root secret 456');
      await p.click('.card button[data-act=root-password]');
      await admin(p);
      for (let i = 0; i < 60 && !out.posts.some((x) => x.action === 'root-password'); i++) await wait(250);
      await wait(800);
      // (1.15.6, helper 4) root's own SSH keys: a box under root login, a key added through the admin password
      const blob = Buffer.concat([Buffer.from([0, 0, 0, 11]), Buffer.from('ssh-ed25519'), Buffer.from([0, 0, 0, 32]), Buffer.alloc(32, 7)]);
      const rkey = 'ssh-ed25519 ' + blob.toString('base64') + ' me@laptop';
      await p.waitForSelector('.root-keys textarea');
      await p.fill('.root-keys textarea', rkey);
      await p.click('.root-keys button[data-act=root-key-add]');
      await admin(p);
      for (let i = 0; i < 60 && !out.posts.some((x) => x.action === 'root-key-add'); i++) await wait(250);
      await p.waitForSelector('.root-keys .pu-key', {timeout: 15000}).catch(() => {});
      const rk = await p.evaluate(() => ({keys: Array.from(document.querySelectorAll('.root-keys .pu-kc')).map((x) => x.textContent),
        del: !!document.querySelector('.root-keys button[data-act=root-key-del]')}));
      ok(out.posts.some((x) => x.action === 'root-key-add' && x.args && x.args.key === rkey) && rk.keys.join() === 'me@laptop' && rk.del,
         W + "root's key added and listed with its remove button: " + JSON.stringify(rk));
      await p.screenshot({path: cfg.shots + '/users-rootkey-' + vw[2] + '.png'});
      // Add a user: the sheet in its "new" form, the pair there too
      await p.click('button[data-act=user-new]');
      await p.waitForSelector('#sheet:not([hidden]) button[data-act=user-add]');
      await p.fill('#sheet input[aria-label="User name"]', 'zora');
      await p.fill('#sheet .pw-a', 'zora secret 77');
      ok(await p.evaluate(() => document.querySelector('#sheet button[data-act=user-add]').disabled), W + 'a new user: the repeat missing, Add disabled');
      await p.screenshot({path: cfg.shots + '/users-add-desktop.png'});
      await p.keyboard.press('Escape');
      ok(!errors.length, W + 'page errors: ' + JSON.stringify(errors));
    } catch (e) {
      out.bad.push(W + 'the run: ' + String(e).slice(0, 400));
      await p.screenshot({path: cfg.shots + '/users-' + vw[2] + '-fail.png', fullPage: true}).catch(() => {});
    }
    await ctx.close();
  }
  await b.close();
  console.log(JSON.stringify(out));
})();
