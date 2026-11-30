// The page half of test/review562_esp_address.py (esp32/PROTOCOL.md 15): on ZIGMon's dashboard, the gateway's
// card with its address and how it was set, the offline hint and its Change address… button, the dialog (a
// different device refused and said in it, then the new address taken); on the gateway's own page (webmock),
// the opt-in "Tell ZIGMon when my address changes" with its help and ZIGMon's address. Prints one JSON line:
// {bad: [...], said: [...], checked: n}.
const { chromium } = require('playwright');
const fs = require('fs');
const cfg = JSON.parse(process.env.H_CFG);
const wait = ms => new Promise(r => setTimeout(r, ms));
const out = {bad: [], said: [], checked: 0};
const ok = (cond, what) => { out.checked++; if (!cond) out.bad.push(what); return cond; };
fs.mkdirSync(cfg.shots, {recursive: true});
(async () => {
  const b = await chromium.launch();
  try {
    const ctx = await b.newContext({viewport: {width: 1300, height: 1100}, colorScheme: 'dark'});
    const p = await ctx.newPage();
    const errors = [];
    p.on('pageerror', e => errors.push(String(e).slice(0, 300)));
    p.setDefaultTimeout(20000);
    await p.goto(cfg.base + '/');
    await p.evaluate(async () => fetch('?api=login', {method: 'POST', credentials: 'same-origin',
      headers: {'Content-Type': 'application/json'}, body: JSON.stringify({name: 'owner', password: 'owner pass 12'})}));
    await p.goto(cfg.base + '/');
    await p.waitForFunction(() => window.STATE && STATE.status && (STATE.status.esp || {}).gateways, null, {timeout: 20000});
    await p.evaluate(() => { showTab('control'); showControlSection('dev-devices'); });
    // (5.62.1) the gateway is a tile; its address, the hint and the actions are in its sheet
    await p.waitForSelector('#esp-host .esp-gwt', {timeout: 20000});
    await p.evaluate(() => espGwOpen(document.querySelector('#esp-host .esp-gwt').dataset.gw));
    await p.waitForSelector('#esp-sheet:not([hidden]) .esp-sh-box', {timeout: 5000});
    // offline at its old address: the hint and its button
    const hint = await p.waitForSelector('#esp-sheet .esp-addr-hint', {timeout: 30000}).catch(() => null);
    ok(!!hint, 'no offline hint on the card');
    const card = await p.evaluate(() => {
      const c = document.querySelector('#esp-sheet .esp-sh-box');
      const f = Array.from(c.querySelectorAll('.esp-fact')).filter(x => /Address/.test(x.querySelector('.k').textContent))[0];
      const hh = c.querySelector('.esp-addr-hint');
      return {fact: f ? f.querySelector('.v').textContent : '', hint: hh ? hh.textContent : '',
              acts: Array.from(c.querySelectorAll('.esp-gw-acts button')).map(x => x.textContent.trim())};
    });
    ok(/127\.0\.0\.4:\d+/.test(card.fact) && /announced by the gateway/.test(card.fact), 'the address fact: ' + card.fact);
    ok(/Did its address change\?/.test(card.hint) && /Change address/.test(card.hint) && /mDNS/.test(card.hint)
       && /reflector across VLANs/.test(card.hint), 'the hint: ' + card.hint);
    ok(card.acts.some(t => /Change address/.test(t)), 'no Change address… among the actions: ' + card.acts);
    try { await hint.screenshot({path: cfg.shots + '/offline-hint.png'}); } catch (e) { out.said.push('shot: ' + e); }
    // the dialog: a different device first
    await p.click('#esp-sheet .esp-addr-hint-btn');
    await p.waitForSelector('#zmodal:not([hidden]) .esp-addr-in');
    const dlg = await p.evaluate(() => ({title: document.getElementById('zmodal-title').textContent,
      text: document.getElementById('zmodal-body').textContent, host: document.querySelector('.esp-addr-in').value,
      port: document.querySelector('.esp-port-in').value, refind: document.querySelector('.esp-refind-sw input').checked}));
    ok(/Change the address of Hall/.test(dlg.title), 'the title: ' + dlg.title);
    ok(/127\.0\.0\.4/.test(dlg.host) && /^\d+$/.test(dlg.port) && dlg.refind === true, 'the fields: ' + JSON.stringify(dlg));
    ok(/certificate paired with/.test(dlg.text) && /signed hello/.test(dlg.text), 'the dialog says what is checked: ' + dlg.text.slice(0, 200));
    const [oh, op] = cfg.other.split(':');
    await p.fill('.esp-addr-in', oh);
    await p.fill('.esp-port-in', op);
    await p.click('#zmodal-foot .btn.primary');
    const said = await p.waitForSelector('#zmodal-body .zm-said', {timeout: 20000}).catch(() => null);
    const saidText = said ? await said.textContent() : '';
    ok(/a different device answers there/.test(saidText), 'the refusal in the dialog: ' + saidText);
    try { await p.screenshot({path: cfg.shots + '/dialog-refused.png'}); } catch (e) { out.said.push('shot: ' + e); }
    // then the right one: same certificate and key
    await p.fill('.esp-addr-in', cfg.new_host);
    await p.fill('.esp-port-in', String(cfg.new_port));
    await p.click('#zmodal-foot .btn.primary');
    await p.waitForFunction(() => document.getElementById('zmodal').hidden, null, {timeout: 20000}).catch(() => null);
    ok(await p.evaluate(() => document.getElementById('zmodal').hidden), 'the dialog stayed open');
    const want = cfg.new_host + ':' + cfg.new_port;
    const after = await p.waitForFunction(w => {
      const c = document.querySelector('#esp-sheet .esp-sh-box');
      const f = c && Array.from(c.querySelectorAll('.esp-fact')).filter(x => /Address/.test(x.querySelector('.k').textContent))[0];
      const t = f ? f.querySelector('.v').textContent : '';
      return t.indexOf(w) >= 0 && /changed by hand/.test(t) ? t : false;
    }, want, {timeout: 20000}).then(h => h.jsonValue()).catch(() => '');
    ok(!!after && /by owner/.test(after), 'the card after the change: ' + after);
    const back = await p.waitForFunction(() => {
      const c = document.querySelector('#esp-sheet .esp-sh-box');
      return c && !c.querySelector('.esp-addr-hint') && /Online/.test(c.querySelector('.esp-status').textContent);
    }, null, {timeout: 20000}).then(() => true).catch(() => false);
    ok(back, 'not online again on the card');
    try { await (await p.$('#esp-sheet .esp-sh-h')).screenshot({path: cfg.shots + '/card-after.png'}); } catch (e) { out.said.push('shot: ' + e); }
    ok(!errors.length, 'page errors: ' + errors.join(' | '));
    await ctx.close();

    // ---- the gateway's own ZIGMon page: the opt-in
    for (const vw of [[1280, 1000, 'desktop'], [390, 900, 'phone']]) {
      const c2 = await b.newContext({viewport: {width: vw[0], height: vw[1]}, colorScheme: 'dark'});
      const q = await c2.newPage();
      const errs = [];
      q.on('pageerror', e => errs.push(String(e).slice(0, 300)));
      await q.goto(cfg.webmock + '/#/zigmon');
      const form = await q.waitForSelector('form.announce', {timeout: 20000}).catch(() => null);
      ok(!!form, vw[2] + ': no announce card on the ZIGMon page');
      if (!form) { await c2.close(); continue; }
      const t = await q.evaluate(() => {
        const f = document.querySelector('form.announce');
        return {text: f.textContent, on: f.querySelector('input[type=checkbox]').checked, url: f.querySelector('input[name=announce_url]').value,
                wide: document.documentElement.scrollWidth <= window.innerWidth + 1};
      });
      ok(/Tell ZIGMon when my address changes/.test(t.text) && /needs this gateway to reach ZIGMon/.test(t.text)
         && /firewall rule/.test(t.text) && /finds the gateway by itself/.test(t.text), vw[2] + ': the help: ' + t.text.slice(0, 300));
      ok(t.on === (vw[2] === 'phone'), vw[2] + ': ' + (vw[2] === 'phone' ? 'not kept on from the desktop' : 'on by default'));
      ok(t.wide, vw[2] + ': the page scrolls sideways');
      if (vw[2] === 'desktop') {
        ok(t.url === 'https://192.168.1.10', 'the suggested address: ' + t.url);
        await q.fill('form.announce input[name=announce_url]', 'not a url');
        await q.check('form.announce input[type=checkbox]');
        await q.click('form.announce button[type=submit]');
        await wait(600);
        const bad1 = await q.evaluate(() => document.querySelector('form.announce .badge').textContent);
        ok(bad1 === 'Off', 'a bad address taken: ' + bad1);
        await q.fill('form.announce input[name=announce_url]', 'https://192.168.1.10');
        await q.click('form.announce button[type=submit]');
        const on = await q.waitForFunction(() => { const f = document.querySelector('form.announce'); return f && f.querySelector('.badge').textContent === 'On'; }, null, {timeout: 8000}).then(() => true).catch(() => false);
        ok(on, 'not on after saving');
        const st = await q.evaluate(() => document.querySelector('form.announce .announce-state').textContent);
        ok(/ZIGMon has been told/.test(st), 'the state: ' + st);
      }
      try { await (await q.$('form.announce')).screenshot({path: cfg.shots + '/' + vw[2] + '-gateway-announce.png'}); } catch (e) { out.said.push('shot: ' + e); }
      ok(!errs.length, vw[2] + ': gateway page errors: ' + errs.join(' | '));
      await c2.close();
    }
  } catch (e) {
    out.bad.push('the script: ' + String(e && e.stack || e).slice(0, 600));
  } finally {
    await b.close();
    console.log(JSON.stringify(out));
  }
})();
