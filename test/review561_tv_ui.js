// The page half of test/review561_tv_ui.py: Add TV's choice of kind, an Apple TV paired with its
// PIN, the Apple TV's and the LG's cards and remotes, Settings - Devices - TVs, at a desktop's
// width and a phone's. Prints one JSON line: {bad: [...], said: [...], checked: n}.
const { chromium } = require('playwright');
const cfg = JSON.parse(process.env.H_CFG);
const shots = process.env.H_SHOTS || '';
const wait = ms => new Promise(r => setTimeout(r, ms));
const out = {bad: [], said: [], checked: 0};
const ok = (cond, what) => { out.checked++; if (!cond) out.bad.push(what); return cond; };
const shot = async (loc, name) => { if (shots && loc) { try { await loc.screenshot({path: shots + '/' + name}); out.said.push('shot ' + name); } catch (e) { out.said.push('no shot ' + name + ': ' + e); } } };
const press = async (loc) => { await loc.dispatchEvent('pointerdown', {button: 0}); await loc.dispatchEvent('pointerup', {button: 0}); };
let b = null;
(async () => {
  b = await chromium.launch();
  for (const vw of [[1440, 1900, 'desktop'], [390, 2600, 'phone']]) {
    const ctx = await b.newContext({viewport: {width: vw[0], height: vw[1]}, colorScheme: 'dark', deviceScaleFactor: 2});
    const p = await ctx.newPage();
    const errors = [];
    p.on('pageerror', e => errors.push(String(e).slice(0, 300)));
    p.setDefaultTimeout(15000);
    await p.goto(cfg.base + '/');
    await p.evaluate(async () => fetch('?api=login', {method: 'POST', credentials: 'same-origin',
      headers: {'Content-Type': 'application/json'}, body: JSON.stringify({name: 'owner', password: 'owner pass 12'})}));
    await p.goto(cfg.base + '/');
    await p.waitForFunction(() => window.STATE && STATE.status && ((STATE.status.tv || {}).tvs || []).length >= 3, null, {timeout: 15000});
    await p.evaluate(() => showTab('overview'));
    await wait(1500);
    const W = vw[2] + ': ';
    const page = await p.content();
    ok(!cfg.secrets.some(s => page.includes(s)), W + 'a secret in the page');
    // ---- the Apple TV's card
    const card = p.locator('#overview-custom .tv-dev').filter({hasText: 'Living room Apple TV'}).first();
    const info = await card.evaluate(c => ({
      text: c.textContent, tag: (c.querySelector('.dev-band .tag') || {}).textContent, mdl: (c.querySelector('.head .mdl') || {}).textContent,
      vol: Array.from(c.querySelectorAll('.tv-vol .tv-k')).map(x => x.dataset.key), nav: Array.from(c.querySelectorAll('.tv-nav .tv-k')).map(x => x.dataset.key || 'more'),
      favs: c.querySelectorAll('.tv-fav').length, w: c.getBoundingClientRect().width, sw: c.scrollWidth, desc: (c.querySelector('.head .desc') || {}).textContent
    })).catch(() => null);
    if (ok(info, W + 'no Apple TV card on the Overview')) {
      ok(info.tag === 'on' && /Apple TV · Apple TV 4K \(3rd gen\)/.test(info.mdl), W + 'its pill and model: ' + info.tag + ' / ' + info.mdl);
      ok(JSON.stringify(info.vol) === JSON.stringify(['KEY_VOLDOWN', 'KEY_PLAYPAUSE', 'KEY_VOLUP']), W + 'no mute, play / pause: ' + JSON.stringify(info.vol));
      ok(JSON.stringify(info.nav) === JSON.stringify(['KEY_MENU', 'KEY_HOME', 'KEY_APP_SWITCHER', 'more']), W + 'Menu, Home, the switcher: ' + JSON.stringify(info.nav));
      ok(info.favs === 4 && /Started Netflix/.test(info.desc), W + 'the favourites and what it started: ' + info.favs + ' ' + info.desc);
      ok(info.sw <= info.w + 1, W + 'the card overflows');
    }
    await card.scrollIntoViewIfNeeded();
    await shot(card, vw[2] + '-appletv-card.png');
    const lgc = p.locator('#overview-custom .tv-dev').filter({hasText: 'Bedroom LG'}).first();
    const li = await lgc.evaluate(c => ({state: (c.querySelector('.tv-dev-state .w span') || {}).textContent,
      src: c.querySelector('.tv-nav .tv-k[data-key=KEY_SOURCE]') ? c.querySelector('.tv-nav .tv-k[data-key=KEY_SOURCE]').getAttribute('aria-label') : '', mute: !!c.querySelector('.tv-vol .tv-k[data-key=KEY_MUTE]')})).catch(() => null);
    ok(li && /volume 12/.test(li.state) && li.src === 'Inputs' && li.mute, W + 'the LG card: ' + JSON.stringify(li));
    await lgc.scrollIntoViewIfNeeded();
    await shot(lgc, vw[2] + '-lg-card.png');
    if (vw[2] === 'desktop') {
      await press(card.locator('.tv-pad .ok'));
      await press(card.locator('.tv-vol .tv-k[data-key=KEY_PLAYPAUSE]'));
      await wait(500);
      out.said.push('pressed: select, play/pause');
    }
    // ---- the Apple TV's remote
    await card.locator('.tv-nav .tv-k[aria-label="The whole remote"]').click();
    await p.waitForSelector('#zmodal:not([hidden]) .tv-remote.tv-rb-apple');
    await wait(400);
    const rem = await p.evaluate(() => {
      const r = document.querySelector('#zmodal .tv-remote');
      const ks = Array.from(r.querySelectorAll('.tv-k')).map(x => x.dataset.key).filter(Boolean);
      return {keys: ks, swipe: !!r.querySelector('.tv-swipe'), colours: r.querySelectorAll('.tv-colours').length, type: !!r.querySelector('.tv-type'),
              note: (r.querySelector('.tv-remote-note') || {}).textContent, ok: r.querySelector('.tv-bigpad .ok').getAttribute('aria-label')};
    });
    ok(!rem.keys.includes('KEY_5') && !rem.keys.includes('KEY_MUTE') && !rem.keys.includes('KEY_RED') && rem.colours === 0,
       W + 'the Apple remote has keys it has not: ' + JSON.stringify(rem.keys));
    ok(['KEY_MENU', 'KEY_HOME', 'KEY_APP_SWITCHER', 'KEY_SKIP_BACK', 'KEY_PLAYPAUSE', 'KEY_SKIP_FWD', 'KEY_VOLUP', 'KEY_SCREENSAVER'].every(k => rem.keys.includes(k)),
       W + 'the Apple remote\'s own keys: ' + JSON.stringify(rem.keys));
    ok(rem.swipe && !rem.type && /does not type/.test(rem.note || '') && rem.ok === 'Select', W + 'the swipe, no typing: ' + JSON.stringify(rem));
    if (vw[2] === 'desktop') {
      const sw = await p.locator('#zmodal .tv-swipe').boundingBox();
      await p.mouse.move(sw.x + 40, sw.y + sw.height / 2);
      await p.mouse.down();
      await p.mouse.move(sw.x + 80, sw.y + sw.height / 2, {steps: 4});
      await p.mouse.move(sw.x + 120, sw.y + sw.height / 2, {steps: 4});
      await p.mouse.up();
      await press(p.locator('#zmodal .tv-remote .tv-k[data-key=KEY_APP_SWITCHER]'));
      await wait(900);
      out.said.push('swiped right, the app switcher');
    }
    await shot(p.locator('#zmodal-box'), vw[2] + '-appletv-remote.png');
    await p.evaluate(() => closeZModal());
    // ---- the LG's remote
    await lgc.locator('.tv-nav .tv-k[aria-label="The whole remote"]').click();
    await p.waitForSelector('#zmodal:not([hidden]) .tv-remote.tv-rb-lg');
    await wait(400);
    const lr = await p.evaluate(() => {
      const r = document.querySelector('#zmodal .tv-remote');
      return {inputs: Array.from(r.querySelectorAll('.tv-input span')).map(x => x.textContent), nums: r.querySelectorAll('.tv-k[data-key=KEY_5]').length,
              colours: r.querySelectorAll('.tv-colours .tv-k').length, top: (r.querySelector('.tv-st') || {}).textContent, type: !!r.querySelector('.tv-type')};
    });
    ok(JSON.stringify(lr.inputs) === JSON.stringify(['HDMI 1', 'PlayStation', 'HDMI 3']) && lr.nums === 1 && lr.colours === 4 && lr.type
       && /vol 12/.test(lr.top), W + 'the LG remote: ' + JSON.stringify(lr));
    if (vw[2] === 'desktop') {
      await p.locator('#zmodal .tv-input').filter({hasText: 'PlayStation'}).click();
      await press(p.locator('#zmodal .tv-bigpad .tv-k[data-key=KEY_UP]'));
      await wait(700);
      out.said.push('the LG: PlayStation, up');
    }
    await shot(p.locator('#zmodal-box'), vw[2] + '-lg-remote.png');
    await p.evaluate(() => closeZModal());
    // ---- Settings - Devices - TVs
    await p.evaluate(() => { showTab('control'); showControlSection('dev-devices'); });
    await p.waitForSelector('#tv-host .tv-row', {timeout: 15000});
    await wait(800);
    const rows = await p.evaluate(() => Array.from(document.querySelectorAll('#tv-host .tv-row')).map(r => ({
      text: r.textContent, brand: (r.querySelector('.tv-brand') || {}).textContent, toast: !!r.querySelector('.tv-toast-opt input:checked'),
      wol: Array.from(r.querySelectorAll('.tv-acts .btn')).some(x => /Wake-on-LAN/.test(x.title || x.dataset.said || ''))
    })));
    const ar = rows.find(r => /Living room Apple TV/.test(r.text));
    if (ok(ar, W + 'no Apple TV in Settings')) {
      ok(ar.brand === 'Apple TV' && /Keys\s*set ••[0-9a-f]{2}/.test(ar.text) && /Identity\s*checked each time/.test(ar.text) && !ar.wol,
         W + 'the Apple TV in Settings: ' + ar.text.slice(0, 300));
    }
    const lrw = rows.find(r => /Bedroom LG/.test(r.text));
    ok(lrw && lrw.brand === 'LG' && /Client-key\s*set ••/.test(lrw.text) && lrw.toast && lrw.wol && /PlayStation/.test(lrw.text), W + 'the LG in Settings: ' + JSON.stringify(lrw && lrw.text.slice(0, 300)));
    ok(rows.some(r => r.brand === 'Samsung' && /Kitchen Samsung/.test(r.text)), W + 'the Samsung in Settings');
    await shot(p.locator('#tv-card'), vw[2] + '-tvs-card.png');
    // ---- Add TV: the kind first
    await p.evaluate(() => tvAddDialog());
    await p.waitForSelector('#zmodal:not([hidden]) .tv-brands');
    const tiles = await p.evaluate(() => Array.from(document.querySelectorAll('#zmodal .tv-brand-tile')).map(x => x.dataset.brand));
    ok(JSON.stringify(tiles) === JSON.stringify(['samsung', 'apple', 'lg']), W + 'the kinds: ' + JSON.stringify(tiles));
    await wait(300);
    await shot(p.locator('#zmodal-box'), vw[2] + '-add-kind.png');
    await p.click('#zmodal .tv-brand-tile[data-brand=apple]');
    await p.waitForSelector('#zmodal .tv-found-row', {timeout: 8000});
    const found = await p.evaluate(() => document.querySelector('#zmodal .tv-found').textContent);
    ok(/Living Room/.test(found) && /Apple TV 4K \(3rd gen\)/.test(found) && /added already/.test(found), W + 'the search: ' + found);
    ok(/Add an Apple TV/.test(await p.evaluate(() => document.getElementById('zmodal-title').textContent)), W + 'the title');
    await wait(300);
    await shot(p.locator('#zmodal-box'), vw[2] + '-add-appletv.png');
    if (vw[2] === 'desktop') {
      // the second Apple TV, by its address and port, paired with its PIN from the page
      await p.fill('#zmodal .esp-addr', 'localhost');
      await p.fill('#zmodal input[placeholder="as the TV calls itself"]', 'Bedroom Apple TV');
      await p.click('#zmodal .tv-adv summary');
      await p.fill('#zmodal .tv-adv input', String(cfg.port2));
      await p.locator('#zmodal-foot .btn').filter({hasText: 'Add'}).click();
      await p.waitForSelector('#zmodal .tv-pair-atv', {timeout: 10000});
      await wait(300);
      await shot(p.locator('#zmodal-box'), 'appletv-pair-start.png');
      await p.locator('#zmodal-foot .btn').filter({hasText: 'Pair now'}).click();
      await p.waitForSelector('#zmodal .tv-pin-d', {timeout: 10000});
      const head = await p.evaluate(() => document.querySelector('#zmodal .tv-pair-t b').textContent);
      ok(head === 'Enter the PIN shown on the Apple TV', W + 'the PIN words: ' + head);
      await wait(400);
      await p.keyboard.type('05');
      await wait(200);
      await shot(p.locator('#zmodal-box'), 'appletv-pair-pin.png');
      await p.keyboard.type('00');
      await p.waitForFunction(() => /not the PIN/.test((document.querySelector('#zmodal .tv-pair-t b') || {}).textContent || ''), null, {timeout: 10000})
        .then(() => ok(true, ''), () => ok(false, W + 'a wrong PIN not said'));
      await wait(300);
      await shot(p.locator('#zmodal-box'), 'appletv-pair-wrong.png');
      await p.locator('#zmodal-foot .btn').filter({hasText: 'Show a new PIN'}).click();
      await p.waitForSelector('#zmodal .tv-pin-d:not([disabled])', {timeout: 10000});
      await wait(300);
      await p.keyboard.type(cfg.pin2);
      await p.waitForFunction(() => /^Paired$/.test((document.querySelector('#zmodal .tv-pair-t b') || {}).textContent || ''), null, {timeout: 10000})
        .then(() => ok(true, ''), () => ok(false, W + 'the right PIN did not pair'));
      await wait(300);
      await shot(p.locator('#zmodal-box'), 'appletv-paired.png');
      await p.locator('#zmodal-foot .btn').filter({hasText: 'Done'}).click();
      await wait(500);
      // the LG's pairing dialog says it the LG's way
      await p.evaluate(() => tvAddDialog('lg'));
      await p.waitForSelector('#zmodal .tv-found');
      ok(/Add an LG TV/.test(await p.evaluate(() => document.getElementById('zmodal-title').textContent)), W + 'the LG title');
      await wait(1500);
      await shot(p.locator('#zmodal-box'), 'add-lg.png');
      await p.evaluate(() => closeZModal());
      const lgRow = await p.evaluate(() => (TV.d.tvs || []).find(t => t.brand === 'lg'));
      await p.evaluate(t => tvPairDialog(t), lgRow);
      const lgSays = await p.evaluate(() => document.querySelector('#zmodal .tv-pair-t span').textContent);
      ok(/LG Remote App/.test(lgSays), W + 'the LG pairing words: ' + lgSays);
      await p.evaluate(() => closeZModal());
    }
    // the editors offer each its own
    const aopts = await p.evaluate(dev => doOptionsFor(STATE.status, dev).map(o => o[0]), cfg.adev);
    ok(aopts.includes('key:KEY_PLAYPAUSE') && !aopts.includes('volume:mute') && aopts.some(o => /^app:com\.netflix/.test(o)), W + 'the Apple TV\'s do: ' + JSON.stringify(aopts));
    const lopts = await p.evaluate(dev => doOptionsFor(STATE.status, dev).map(o => o[0]), cfg.ldev);
    ok(lopts.includes('input:HDMI_2') && lopts.includes('volume:20') && lopts.some(o => /^toast:/.test(o)), W + 'the LG\'s do: ' + JSON.stringify(lopts));
    ok(!errors.length, W + 'page errors: ' + errors.join(' | '));
    await ctx.close();
  }
  await b.close();
  console.log(JSON.stringify(out));
})().catch(async e => {
  out.bad.push('the script: ' + String(e && e.stack || e).slice(0, 600));
  console.log(JSON.stringify(out));
  try { if (b) await b.close(); } catch (x) { /* gone */ }
  process.exit(0);
});
