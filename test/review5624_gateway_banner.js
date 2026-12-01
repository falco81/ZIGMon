// The page half of test/review5624_gateway_banner.py: the gateway's banner for a request asked of ZIGMon, in each of ZIGMon's
// answers (core_reqanswer's view) - on the EFR32 page (the user's "Zigbee router (EmberZNet) 8.0.3.0 (64 children)") and the
// Firmware page - with its words and actions; Ask again / Dismiss call the gateway. Desktop and phone, screenshots into
// cfg.shots. Prints one JSON line: {bad, checked}.
const { chromium } = require('playwright');
const fs = require('fs');
const cfg = JSON.parse(process.env.H_CFG);
const out = {bad: [], checked: 0};
const ok = (cond, what) => { out.checked++; if (!cond) out.bad.push(what); return cond; };
fs.mkdirSync(cfg.shots, {recursive: true});
const TITLE = 'Zigbee router (EmberZNet) 8.0.3.0 (64 children)';
const WANT = {
  'efr32-req-waiting': {view: 'waiting', kind: 'info', has: [TITLE + ' asked', 'waiting for ZIGMon to send it'], btns: ['Cancel']},
  'efr32-req-noanswer': {view: 'no_answer', kind: 'warn', has: [TITLE + ' asked', 'ZIGMon has not answered', 'older than 5.62.4 or offline'],
                         btns: ['Ask again', 'Cancel']},
  'efr32-req-admin': {view: 'awaiting_admin', kind: 'warn', has: ['ZIGMon ignores install requests from gateways', TITLE,
                      'Settings → Devices → Firmware', 'Send now'], btns: ['Ask again', 'Dismiss']},
  'efr32-req-refused': {view: 'refused', kind: 'warn', has: ['ZIGMon did not send ' + TITLE, 'holds another image'], btns: ['Ask again', 'Dismiss']},
  'efr32-req-sending': {view: 'sending', kind: 'info', has: ['ZIGMon is sending it…', TITLE], btns: []},
  'fw-req-noanswer': {view: 'no_answer', kind: 'warn', has: ['Install of 1.0.4 asked', 'ZIGMon has not answered', 'older than 5.62.4'], btns: ['Ask again', 'Cancel']},
  'fw-req-admin': {view: 'awaiting_admin', kind: 'warn', has: ['ZIGMon ignores install requests from gateways', 'Install of 1.0.4', 'Send now'],
                   btns: ['Ask again', 'Dismiss']},
};
(async () => {
  const b = await chromium.launch();
  // the phone first: the desktop pass then asks again and cancels (the mocks' state)
  for (const vw of [[400, 1000, 'phone'], [1280, 900, 'desktop']]) {
    for (const [state, port] of Object.entries(cfg.ports)) {
      const want = WANT[state];
      const W = vw[2] + '/' + state + ': ';
      const ctx = await b.newContext({viewport: {width: vw[0], height: vw[1]}, colorScheme: 'dark', deviceScaleFactor: 2});
      const p = await ctx.newPage();
      const errors = [], calls = [];
      p.on('pageerror', (e) => errors.push(String(e).slice(0, 300)));
      p.on('request', (r) => { if (r.method() === 'POST') calls.push(r.url().replace(/^.*\/api/, '')); });
      p.setDefaultTimeout(20000);
      try {
        const efr = state.startsWith('efr32');
        await p.goto('http://127.0.0.1:' + port + (efr ? '/#/m/efr32radio' : '/#/firmware'));
        await p.waitForSelector('.fw-req', {timeout: 20000});
        await p.waitForTimeout(efr ? 2200 : 600);
        const t = await p.evaluate(() => {
          const e = document.querySelector('.fw-req');
          return {view: e.dataset.view, cls: e.className, text: e.innerText.replace(/\s+/g, ' '),
                  btns: Array.from(e.querySelectorAll('button')).map((x) => x.textContent.trim()),
                  wide: document.documentElement.scrollWidth > window.innerWidth + 1};
        });
        ok(t.view === want.view, W + 'the view: ' + t.view);
        ok(t.cls.split(' ').includes(want.kind), W + 'its kind: ' + t.cls);
        for (const x of want.has) ok(t.text.includes(x), W + 'says "' + x + '": ' + t.text);
        ok(!t.text.includes('(64children)'), W + 'the variant\'s id instead of its label: ' + t.text);
        ok(JSON.stringify(t.btns) === JSON.stringify(want.btns), W + 'its buttons: ' + JSON.stringify(t.btns));
        ok(!t.wide, W + 'wider than the screen');
        const el = await p.$('.fw-req');
        await el.scrollIntoViewIfNeeded();
        await p.evaluate(() => { const x = document.querySelector('.fw-req'); x.style.margin = '0'; });
        await el.screenshot({path: cfg.shots + '/gateway-' + state + '-' + vw[2] + '.png'});
        if (vw[2] === 'desktop' && want.btns.includes('Ask again')) {
          // Ask again: the gateway asks once more (a new request), the banner waits again
          await p.click('.fw-req button[data-act="again"]');
          await p.waitForFunction(() => (document.querySelector('.fw-req') || {}).dataset && document.querySelector('.fw-req').dataset.view === 'waiting', null, {timeout: 8000})
            .then(() => ok(true, ''), () => ok(false, W + 'after Ask again the banner does not wait again'));
          ok(calls.some((c) => c.endsWith(efr ? '/fw_mode_request_again' : '/fw/request/again')), W + 'Ask again not called: ' + calls.join(' '));
          // Cancel: gone
          await p.click('.fw-req button[data-act="cancel"]');
          await p.waitForFunction(() => !document.querySelector('.fw-req'), null, {timeout: 8000})
            .then(() => ok(true, ''), () => ok(false, W + 'the banner stayed after Cancel'));
        }
      } catch (e) {
        ok(false, W + String(e).slice(0, 300));
      }
      ok(!errors.length, W + 'page errors: ' + errors.join(' / '));
      await ctx.close();
    }
  }
  await b.close();
  console.log(JSON.stringify(out));
})();
