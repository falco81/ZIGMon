// The page half of test/esp32_ble_phones_ui.py: BLE presence's "Add a phone" guide (PROTOCOL.md 11.13) in its three
// states, the phone tag's card and form, Find nearby's phone rows - at a desktop's width and a phone's, with
// screenshots into cfg.shots. Prints one JSON line: {bad: [...], said: [...], checked: n}.
const { chromium } = require('playwright');
const fs = require('fs');
const cfg = JSON.parse(process.env.H_CFG);
const out = {bad: [], said: [], checked: 0};
const ok = (cond, what) => { out.checked++; if (!cond) out.bad.push(what); return cond; };
const wait = (ms) => new Promise((r) => setTimeout(r, ms));
fs.mkdirSync(cfg.shots, {recursive: true});

// the guide as the page draws it
const guide = () => {
  const steps = Array.from(document.querySelectorAll('#sheet .ph-step')).map((s) => ({
    cls: s.className, n: s.querySelector('.ph-n').textContent, t: s.querySelector('.ph-t').textContent, text: s.textContent,
    buttons: Array.from(s.querySelectorAll('button, a.btn')).map((b) => b.textContent.trim()),
  }));
  const rows = Array.from(document.querySelectorAll('#sheet .ph-row')).map((r) => ({
    name: r.querySelector('.t').textContent, sub: r.querySelector('.s').textContent, badge: (r.querySelector('.badge') || {}).textContent || '',
    buttons: Array.from(r.querySelectorAll('button')).map((b) => b.textContent.trim()) }));
  return { steps, rows, title: (document.querySelector('#sheet h2') || {}).textContent, forget: !!document.querySelector('#sheet .ph-forget:not([hidden])') };
};
// nothing wider than the window, no button or badge cut off inside the sheet
const fits = () => {
  const over = document.documentElement.scrollWidth > innerWidth + 1;
  const panel = document.querySelector('#sheet .panel');
  const pr = panel ? panel.getBoundingClientRect() : null;
  const clipped = pr ? Array.from(panel.querySelectorAll('button, a.btn, .badge, .ph-t, .help')).filter((b) => {
    const r = b.getBoundingClientRect();
    return r.width && (r.right > pr.right + 1 || r.left < pr.left - 1 || b.scrollWidth > b.clientWidth + 2);
  }).map((b) => b.textContent.trim().slice(0, 40)) : [];
  const overlap = [];
  if (panel) {
    const bs = Array.from(panel.querySelectorAll('.ph-row button, .ph-row .badge, .ph-row .t'));
    for (let i = 0; i < bs.length; i++) for (let j = i + 1; j < bs.length; j++) {
      const a = bs[i].getBoundingClientRect(), b = bs[j].getBoundingClientRect();
      if (a.width && b.width && a.left < b.right - 1 && b.left < a.right - 1 && a.top < b.bottom - 1 && b.top < a.bottom - 1 && !bs[i].contains(bs[j])) overlap.push(bs[i].textContent.slice(0, 20) + ' / ' + bs[j].textContent.slice(0, 20));
    }
  }
  return { over, clipped, overlap };
};
async function openGuide(p, base) {
  await p.goto(base + '/#/m/blepresence');
  await p.waitForFunction(() => Array.from(document.querySelectorAll('button')).some((b) => /Add a phone/.test(b.textContent) || b.title === 'Add a phone'), null, {timeout: 15000});
  await p.evaluate(() => Array.from(document.querySelectorAll('.section button')).find((b) => b.title === 'Add a phone').click());
  await p.waitForFunction(() => document.querySelectorAll('#sheet .ph-step').length >= 1, null, {timeout: 10000});
  await wait(300);
}

(async () => {
  const b = await chromium.launch();
  for (const vw of [[1440, 1000, 'desktop'], [390, 860, 'phone']]) {
    const ctx = await b.newContext({viewport: {width: vw[0], height: vw[1]}, colorScheme: 'dark'});
    const p = await ctx.newPage();
    const errors = [];
    p.on('pageerror', (e) => errors.push(String(e).slice(0, 300)));
    p.on('console', (m) => { if (m.type() === 'error' && !/409|405/.test(m.text())) errors.push(m.text().slice(0, 300)); });
    const W = vw[2] + ': ';
    const shot = async (name) => p.screenshot({path: cfg.shots + '/' + vw[2] + '-' + name + '.png'});
    const fit = async (what) => { const f = await p.evaluate(fits); ok(!f.over && !f.clipped.length && !f.overlap.length, W + what + ' does not fit: ' + JSON.stringify(f)); };

    // ---- the remote off: step 1 says so, with a link to the remote's page; 2 and 3 wait
    await openGuide(p, cfg.bases['ble-phones-off']);
    let g = await p.evaluate(guide);
    ok(g.title === 'Add a phone' && g.steps.length === 3, W + 'three steps: ' + JSON.stringify(g));
    ok(/now/.test(g.steps[0].cls) && /Switch on the Bluetooth remote/.test(g.steps[0].t) && g.steps[0].buttons.includes('Open Bluetooth remote'),
      W + 'step 1 asks for the remote: ' + JSON.stringify(g.steps[0]));
    ok(/later/.test(g.steps[1].cls) && /later/.test(g.steps[2].cls) && !g.steps[1].buttons.length, W + 'steps 2 and 3 wait: ' + JSON.stringify(g.steps.slice(1)));
    ok(/Nothing paired yet/.test(g.steps[2].text), W + 'step 3 empty: ' + g.steps[2].text);
    await fit('the guide (remote off)');
    await shot('phone-guide-remote-off');
    // Enter a key by hand: the tag form, kind phone, only the key shown
    await p.evaluate(() => Array.from(document.querySelectorAll('#sheet button')).find((x) => /Enter a key by hand/.test(x.textContent)).click());
    await wait(400);
    const form = await p.evaluate(() => ({ h2: document.querySelector('#sheet h2').textContent, kind: document.querySelector('#sheet [data-key="kind"]').value,
      shown: Array.from(document.querySelectorAll('#sheet .field')).filter((f) => !f.hidden).map((f) => (f.querySelector('[data-key]') || {}).dataset.key),
      irkType: (document.querySelector('#sheet [data-key="irk"]') || {}).type }));
    ok(form.kind === 'irk' && form.shown.includes('irk') && !form.shown.includes('uuid') && !form.shown.includes('mac') && form.irkType === 'password',
      W + 'the key form: ' + JSON.stringify(form));
    await fit('the key form');
    await shot('phone-key-form');
    await p.evaluate(() => Array.from(document.querySelectorAll('#sheet button')).find((x) => x.textContent.trim() === 'Cancel').click());
    await wait(200);

    // ---- pairing open: the countdown; then the phone pairs and is added
    if (vw[2] === 'desktop') {
      await openGuide(p, cfg.bases['ble-phones-pairing']);
      g = await p.evaluate(guide);
      ok(/done/.test(g.steps[0].cls) && /Bluetooth remote is on/.test(g.steps[0].t), W + 'step 1 done: ' + JSON.stringify(g.steps[0]));
      ok(/now/.test(g.steps[1].cls) && /Pairing is open · 1 ?m/.test(g.steps[1].text) && /ZIGMon Remote/.test(g.steps[1].text),
        W + 'step 2: pairing open with its countdown: ' + g.steps[1].text);
      await fit('the guide (pairing)');
      await shot('phone-guide-pairing');
      await p.waitForFunction(() => document.querySelectorAll('#sheet .ph-row').length > 0, null, {timeout: 15000});
      await wait(200);
      g = await p.evaluate(guide);
      const gal = g.rows.find((r) => r.name === 'Galaxy S24') || {};
      ok(gal.buttons.includes('Use for presence') && /identity key came with the pairing/.test(gal.sub), W + 'the paired phone: ' + JSON.stringify(gal));
      ok(/done/.test(g.steps[1].cls) && /now/.test(g.steps[2].cls) && g.forget, W + 'step 2 done, step 3 now, the forget switch: ' + JSON.stringify(g.steps.map((s) => s.cls)));
      await fit('the guide (paired)');
      await shot('phone-guide-paired');
      await p.evaluate(() => Array.from(document.querySelectorAll('#sheet .ph-row button')).find((x) => /Use for presence/.test(x.textContent)).click());
      await p.waitForFunction(() => /Added: Galaxy S24/.test((document.querySelector('.toast') || {}).textContent || ''), null, {timeout: 8000});
      g = await p.evaluate(guide);
      ok(!g.rows.some((r) => r.name === 'Galaxy S24'), W + 'forgotten as a remote after adding: ' + JSON.stringify(g.rows));
      await p.evaluate(() => Array.from(document.querySelectorAll('#sheet button')).find((x) => x.textContent.trim() === 'Done').click());
      await p.waitForFunction(() => Array.from(document.querySelectorAll('.tag-card .ent-name')).some((n) => n.textContent === 'Galaxy S24'), null, {timeout: 8000});
      const card = await p.evaluate(() => { const c = Array.from(document.querySelectorAll('.tag-card')).find((x) => x.querySelector('.ent-name').textContent === 'Galaxy S24');
        return c.querySelector('.ent-sub').textContent; });
      ok(/^Phone · key ••f0$/.test(card), W + 'the new phone tag\'s card: ' + card);
    }

    // ---- phones paired: one already a tag, one to add, a TV without a key
    await openGuide(p, cfg.bases['ble-phones']);
    g = await p.evaluate(guide);
    const anna = g.rows.find((r) => r.name === "Anna's iPhone") || {}, pix = g.rows.find((r) => r.name === 'Pixel 8') || {},
      tv = g.rows.find((r) => r.name === 'Living room TV') || {};
    ok(/added: Anna's phone/.test(anna.badge) && !anna.buttons.length && /Recognised as Anna's phone/.test(anna.sub), W + 'a phone already added: ' + JSON.stringify(anna));
    ok(pix.buttons.includes('Use for presence') && /Connected now/.test(pix.sub), W + 'a phone to add: ' + JSON.stringify(pix));
    ok(/no key/.test(tv.badge) && !tv.buttons.length && /not a phone/.test(tv.sub), W + 'a TV: no button: ' + JSON.stringify(tv));
    ok(/done/.test(g.steps[0].cls) && /done/.test(g.steps[1].cls) && g.steps[1].buttons.includes('Open pairing (2 min)'), W + 'pairing can open again: ' + JSON.stringify(g.steps[1]));
    await fit('the guide (phones paired)');
    await shot('phone-guide-phones');
    await p.evaluate(() => Array.from(document.querySelectorAll('#sheet button')).find((x) => x.textContent.trim() === 'Done').click());
    await wait(300);
    // the tag cards: Anna's phone, a phone by its key
    const cards = await p.evaluate(() => Array.from(document.querySelectorAll('.tag-card')).map((c) => ({ name: c.querySelector('.ent-name').textContent, sub: c.querySelector('.ent-sub').textContent })));
    const ac = cards.find((c) => c.name === "Anna's phone") || {};
    ok(/^Phone · key ••c4$/.test(ac.sub), W + 'the phone tag card: ' + JSON.stringify(ac));
    ok(!(await p.evaluate(() => document.body.textContent)).match(/[0-9a-f]{32}/i), W + 'no key on the page');
    const pg = await p.evaluate(() => ({ over: document.documentElement.scrollWidth > innerWidth + 1 }));
    ok(!pg.over, W + 'the presence page wider than the window');
    await shot('phone-tag-cards');
    // its edit form: the key "unchanged (••c4)"
    await p.evaluate(() => { const c = Array.from(document.querySelectorAll('.tag-card')).find((x) => x.querySelector('.ent-name').textContent === "Anna's phone");
      Array.from(c.querySelectorAll('button')).find((x) => /Edit/.test(x.textContent)).click(); });
    await wait(400);
    const ed = await p.evaluate(() => ({ ph: (document.querySelector('#sheet [data-key="irk"]') || {}).placeholder, kind: document.querySelector('#sheet [data-key="kind"]').value,
      mac: document.querySelector('#sheet [data-key="mac"]').closest('.field').hidden }));
    ok(ed.kind === 'irk' && ed.ph === 'unchanged (••c4)' && ed.mac, W + 'the phone tag\'s edit form: ' + JSON.stringify(ed));
    await shot('phone-tag-edit');
    await p.evaluate(() => Array.from(document.querySelectorAll('#sheet button')).find((x) => x.textContent.trim() === 'Cancel').click());
    await wait(200);
    // Find nearby: the iPhone resolved with Anna's key is "added"; a phone on a rotating address offers Add a phone
    await p.evaluate(() => Array.from(document.querySelectorAll('button')).find((x) => x.textContent.trim() === 'Find nearby').click());
    await p.waitForFunction(() => /found( \(\d+ hidden\))?\./.test((document.querySelector('#sheet .help') || {}).textContent || ''), null, {timeout: 20000});
    await wait(300);
    const near = await p.evaluate(() => Array.from(document.querySelectorAll('.learn-list .item.bt-row')).map((r) => ({
      t: r.querySelector('.t').textContent, badge: (r.querySelector('.bt-side .badge') || {}).textContent || '',
      buttons: Array.from(r.querySelectorAll('button')).map((x) => x.textContent.trim()) })));
    const iph = near.find((x) => /Apple device/.test(x.t)) || {}, sam = near.find((x) => x.t === 'Samsung phone') || {};
    ok(/added: Anna's phone/.test(iph.badge), W + 'the resolved iPhone: ' + JSON.stringify(iph));
    ok(sam.buttons.includes('Add a phone'), W + 'a phone on a rotating address offers Add a phone: ' + JSON.stringify(sam));
    await p.evaluate(() => { const r = Array.from(document.querySelectorAll('.learn-list .item.bt-row')).find((x) => /Samsung phone/.test(x.textContent)); if (r) r.scrollIntoView({block: 'center'}); });
    await wait(150);
    await shot('phone-find-nearby');
    await p.evaluate(() => { const r = Array.from(document.querySelectorAll('.learn-list .item.bt-row')).find((x) => /Samsung phone/.test(x.textContent));
      Array.from(r.querySelectorAll('button')).find((x) => /Add a phone/.test(x.textContent)).click(); });
    await p.waitForFunction(() => document.querySelectorAll('#sheet .ph-step').length === 3, null, {timeout: 8000});
    ok(true, W + 'Add a phone from Find nearby opens the guide');
    ok(!errors.length, W + 'page errors: ' + errors.join(' | '));
    await ctx.close();
  }
  await b.close();
  console.log(JSON.stringify(out));
})().catch((e) => { out.bad.push('crashed: ' + String(e).slice(0, 400)); console.log(JSON.stringify(out)); });
