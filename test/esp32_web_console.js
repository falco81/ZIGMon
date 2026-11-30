// The page half of test/esp32_web_console.py: System > Console on a desktop and a phone, against webmock (state efr32).
// Prints one JSON line: {bad, said, checked}.
const { chromium } = require('playwright');
const cfg = JSON.parse(process.env.H_CFG);
const out = {bad: [], said: [], checked: 0};
const ok = (cond, what) => { out.checked++; if (!cond) out.bad.push(what); return cond; };

const pane = (p) => p.evaluate(() => { const o = document.querySelector('.con-out'); return o ? o.innerText : null; });
const hist = (p) => p.evaluate(() => { try { return JSON.parse(sessionStorage.getItem('gw.console.history') || '[]'); } catch (e) { return ['?']; } });

async function idle(p, ms, W, what) {
  const seen = [];
  const on = (r) => seen.push(r.method() + ' ' + r.url().replace(/^https?:\/\/[^/]+/, ''));
  p.on('request', on);
  await p.waitForTimeout(ms);
  p.off('request', on);
  ok(seen.length === 0, W + 'requests while idle (' + what + '): ' + JSON.stringify(seen.slice(0, 8)));
}

async function waitOut(p, re, W, what) {
  try { await p.waitForFunction((s) => new RegExp(s).test((document.querySelector('.con-out') || {}).innerText || ''), re.source, {timeout: 8000}); } catch (e) { /* checked below */ }
  const t = await pane(p);
  return ok(re.test(t || ''), W + what + ': ' + String(t).slice(-400));
}

(async () => {
  const b = await chromium.launch();
  for (const [name, vw] of [['desktop', [1440, 1000]], ['phone', [390, 844]]]) {
    const W = name + ': ';
    try {
      const ctx = await b.newContext({viewport: {width: vw[0], height: vw[1]}, colorScheme: 'dark', isMobile: name === 'phone', hasTouch: name === 'phone'});
      await ctx.grantPermissions(['clipboard-read', 'clipboard-write'], {origin: 'http://127.0.0.1:' + cfg.ports[name]});
      const p = await ctx.newPage();
      const errors = [], posts = [], gets = [];
      p.on('pageerror', (e) => errors.push(String(e).slice(0, 300)));
      p.on('request', (r) => {
        if (!r.url().endsWith('/api/console')) return;
        if (r.method() === 'POST') posts.push(JSON.parse(r.postData() || '{}'));
        else gets.push(r.url());
      });
      p.setDefaultTimeout(20000);
      await p.goto('http://127.0.0.1:' + cfg.ports[name] + '/#/');
      await p.waitForSelector('#nav a[data-route="/system"]');
      // the nav: Console right under System
      const nav = await p.evaluate(() => Array.from(document.querySelectorAll('#nav a')).map((a) => a.dataset.route));
      const si = nav.indexOf('/system');
      ok(si >= 0 && nav[si + 1] === '/console', W + 'Console under System in the nav: ' + JSON.stringify(nav));
      await p.waitForTimeout(800);
      // open it: no request for the page itself
      const before = posts.length + gets.length;
      let opened = [];
      const onOpen = (r) => opened.push(r.url());
      p.on('request', onOpen);
      await p.click('#nav a[data-route="/console"]');
      await p.waitForSelector('.con-out');
      await p.waitForTimeout(400);
      p.off('request', onOpen);
      ok(opened.length === 0, W + 'the page asked something when it opened: ' + JSON.stringify(opened));
      ok(await p.evaluate(() => document.title.startsWith('Console') && document.querySelector('#nav a[data-route="/console"]').classList.contains('on')), W + 'the title and the nav mark');
      ok(await p.isVisible('.con-empty'), W + 'the empty pane says what to do');
      await idle(p, 5000, W, 'after the open');
      ok(posts.length + gets.length === before, W + 'console requests before any command');
      // the chips
      const chips = await p.$$eval('.con-chip', (bs) => bs.map((x) => x.textContent.replace(/^›/, '')));
      ok(JSON.stringify(chips) === JSON.stringify(['help', 'status', 'efr32radio status', 'mem']), W + 'the chips: ' + JSON.stringify(chips));
      await p.click('.con-chip:has-text("status") >> nth=0');
      await waitOut(p, /zgw>\s*status[\s\S]*ZIGMon Gateway 1\.3\.2/, W, 'the status chip\'s output');
      ok(posts.length === 1 && posts[0].line === 'status', W + 'one POST for the chip: ' + JSON.stringify(posts));
      await p.click('.con-chip:has-text("efr32radio status")');
      await waitOut(p, /EFR32 radio: ZIGMon radio/, W, 'the efr32radio status chip');
      ok(!(await p.isVisible('.con-empty')), W + 'the empty note gone');
      const hs = await p.$$eval('.con-out > div', (ds) => ds.map((d) => Math.round(d.getBoundingClientRect().height)));
      ok(hs.length === 4 && Math.max(...hs) < 200, W + 'the output lines laid out as text (no box per answer): ' + JSON.stringify(hs));
      await idle(p, 5000, W, 'after a command');
      // the command line
      await p.fill('.con-in', 'mem');
      await p.press('.con-in', 'Enter');
      await waitOut(p, /zgw>\s*mem[\s\S]*PSRAM\s+1890 KB/, W, 'mem typed');
      ok((await p.inputValue('.con-in')) === '', W + 'the line emptied after Enter');
      ok(JSON.stringify(await hist(p)) === JSON.stringify(['status', 'efr32radio status', 'mem']), W + 'the history: ' + JSON.stringify(await hist(p)));
      await p.focus('.con-in');
      await p.press('.con-in', 'ArrowUp');
      ok((await p.inputValue('.con-in')) === 'mem', W + 'Up: mem');
      await p.press('.con-in', 'ArrowUp');
      ok((await p.inputValue('.con-in')) === 'efr32radio status', W + 'Up again');
      await p.press('.con-in', 'ArrowDown');
      ok((await p.inputValue('.con-in')) === 'mem', W + 'Down');
      await p.press('.con-in', 'ArrowDown');
      ok((await p.inputValue('.con-in')) === '', W + 'Down past the end: the draft');
      // a secret: masked, not kept
      await p.fill('.con-in', 'wifi set "Home" hunter2222');
      await p.press('.con-in', 'Enter');
      await waitOut(p, /Wi-Fi "Home" \(password set\)/, W, 'wifi set');
      const t = await pane(p);
      ok(!/hunter2222/.test(t) && /wifi set "Home" •+/.test(t), W + 'the password masked in the pane: ' + t.slice(-200));
      ok(!JSON.stringify(await hist(p)).includes('hunter'), W + 'the password kept out of the history');
      // Tab: the names fetched once, on the first Tab
      ok(gets.length === 0, W + 'the names fetched before a Tab');
      await p.fill('.con-in', 'efr');
      await p.press('.con-in', 'Tab');
      await p.waitForFunction(() => document.querySelector('.con-in').value !== 'efr', null, {timeout: 5000}).catch(() => {});
      ok((await p.inputValue('.con-in')) === 'efr32radio ', W + 'Tab completes efr -> ' + JSON.stringify(await p.inputValue('.con-in')));
      await p.fill('.con-in', 'help fin');
      await p.press('.con-in', 'Tab');
      await p.waitForTimeout(200);
      ok((await p.inputValue('.con-in')) === 'help fingerprint ', W + 'Tab completes help\'s argument: ' + JSON.stringify(await p.inputValue('.con-in')));
      await p.fill('.con-in', 'f');
      await p.press('.con-in', 'Tab');
      await p.waitForTimeout(200);
      ok(/fingerprint\s+fw/.test(await pane(p)), W + 'Tab with several names lists them');
      ok(gets.length === 1, W + 'GET /api/console once: ' + gets.length);
      ok(await p.evaluate(() => document.activeElement === document.querySelector('.con-in')), W + 'Tab keeps the focus on the line');
      // a refusal
      await p.fill('.con-in', 'webinit');
      await p.press('.con-in', 'Enter');
      await waitOut(p, /webinit re-opens the first-run password page[^\n]*serial console only/, W, 'webinit refused');
      ok(await p.evaluate(() => { const e = document.querySelectorAll('.con-out .cl-err'); return e.length && getComputedStyle(e[e.length - 1]).color !== getComputedStyle(document.querySelector('.con-out')).color; }), W + 'the refusal styled as an error');
      // a long output: cut, and the pane follows its end
      await p.waitForTimeout(1200);
      await p.fill('.con-in', 'flood');
      await p.press('.con-in', 'Enter');
      await waitOut(p, /output cut at 32 KB/, W, 'the long output cut');
      const sc = await p.evaluate(() => { const o = document.querySelector('.con-out'); return [o.scrollTop + o.clientHeight, o.scrollHeight, o.clientHeight]; });
      ok(sc[0] >= sc[1] - 30 && sc[2] > 150, W + 'auto-scrolled to the end: ' + JSON.stringify(sc));
      // copy
      await p.click('.con-head button[title="Copy the output"]');
      await p.waitForTimeout(300);
      const clip = await p.evaluate(() => navigator.clipboard.readText().catch((e) => 'ERR ' + e));
      ok(/zgw> status\n[\s\S]*zgw> flood/.test(clip) && !/hunter2222/.test(clip), W + 'Copy: ' + clip.slice(0, 120));
      // Ctrl+L
      await p.focus('.con-in');
      await p.keyboard.press('Control+l');
      await p.waitForTimeout(150);
      ok((await pane(p)) === '' && await p.isVisible('.con-empty'), W + 'Ctrl+L cleared the pane');
      // the phone: on screen, no sideways scrolling
      if (name === 'phone') {
        const g = await p.evaluate(() => ({sw: document.documentElement.scrollWidth, iw: innerWidth,
          line: document.querySelector('.con-line').getBoundingClientRect().width, fs: getComputedStyle(document.querySelector('.con-in')).fontSize}));
        ok(g.sw <= g.iw + 1 && g.line > 300, W + 'fits the phone: ' + JSON.stringify(g));
        ok(g.fs === '16px', W + 'the line\'s font 16px (no zoom on focus): ' + g.fs);
      }
      // a reload keeps the history (sessionStorage)
      await p.reload();
      await p.waitForSelector('.con-in');
      await p.focus('.con-in');
      await p.press('.con-in', 'ArrowUp');
      ok((await p.inputValue('.con-in')) === 'flood', W + 'the history after a reload: ' + JSON.stringify(await p.inputValue('.con-in')));
      await p.fill('.con-in', '');
      // reboot: the typed word first, then the request carries it
      await p.waitForTimeout(1200);
      const n0 = posts.length;
      await p.fill('.con-in', 'reboot');
      await p.press('.con-in', 'Enter');
      await p.waitForSelector('#sheet:not([hidden]) input[aria-label="Type reboot"]');
      ok(posts.length === n0 + 1 && !posts[n0].confirm, W + 'reboot asked without the word first');
      await p.click('#sheet button.primary');
      await p.waitForTimeout(300);
      ok(await p.isVisible('#sheet:not([hidden])') && posts.length === n0 + 1, W + 'the sheet stays without the word');
      await p.fill('#sheet input[aria-label="Type reboot"]', 'reboot');
      await p.click('#sheet button.primary');
      await p.waitForSelector('.fw-reboot', {timeout: 8000}).catch(() => {});
      ok(posts.length === n0 + 2 && posts[n0 + 1].confirm === 'reboot' && posts[n0 + 1].line === 'reboot', W + 'reboot sent with its word: ' + JSON.stringify(posts.slice(n0)));
      ok(await p.isVisible('.fw-reboot'), W + 'the page waits for the gateway after reboot');
      ok(errors.length === 0, W + 'page errors: ' + JSON.stringify(errors));
      if (name === 'desktop') await p.screenshot({path: 'console-desktop.png'}).catch(() => {});
      await ctx.close();
    } catch (e) {
      ok(false, W + 'threw: ' + String(e && e.stack || e).slice(0, 600));
    }
  }
  await b.close();
  console.log(JSON.stringify(out));
})();
