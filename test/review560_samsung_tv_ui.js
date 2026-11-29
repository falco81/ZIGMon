// The page half of test/review560_samsung_tv_ui.py: the TV's card on the Overview, its remote,
// Settings - Devices - TVs and pairing, at a desktop's width and a phone's. Prints one JSON line:
// {bad: [...], said: [...], checked: n}. With H_SHOTS set, the screenshots go there.
const { chromium } = require('playwright');
const cfg = JSON.parse(process.env.H_CFG);
const shots = process.env.H_SHOTS || '';
const wait = ms => new Promise(r => setTimeout(r, ms));
const out = {bad: [], said: [], checked: 0};
const ok = (cond, what) => { out.checked++; if (!cond) out.bad.push(what); return cond; };
const shot = async (loc, name) => { if (shots && loc) { try { await loc.screenshot({path: shots + '/' + name}); out.said.push('shot ' + name); } catch (e) { out.said.push('no shot ' + name + ': ' + e); } } };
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
    await p.waitForFunction(() => window.STATE && STATE.status && ((STATE.status.tv || {}).tvs || []).length >= 2, null, {timeout: 15000});
    await p.evaluate(() => showTab('overview'));
    await wait(1500);
    const W = vw[2] + ': ';
    // ---- the TV's card on the Overview
    const card = p.locator('#overview-custom .tv-dev').filter({hasText: 'Living room TV'}).first();
    const info = await card.evaluate(c => ({
      text: c.textContent, tag: (c.querySelector('.dev-band .tag') || {}).textContent, pwr: (c.querySelector('.tv-pwr') || {}).className,
      pad: c.querySelectorAll('.tv-pad .tv-k').length, vol: c.querySelectorAll('.tv-vol .tv-k').length,
      favs: Array.from(c.querySelectorAll('.tv-fav span:last-child')).map(x => x.textContent), screen: (c.querySelector('.tv-screen') || {}).className,
      state: (c.querySelector('.tv-dev-state .w b') || {}).textContent, mdl: (c.querySelector('.head .mdl') || {}).textContent,
      w: c.getBoundingClientRect().width, sw: c.scrollWidth
    })).catch(() => null);
    if (ok(info, W + 'no TV card on the Overview')) {
      ok(info.tag === 'on', W + 'the TV\'s pill: ' + info.tag);
      ok(/ on\b/.test(info.pwr || ''), W + 'the power button not lit: ' + info.pwr);
      ok(info.pad === 5 && info.vol === 3, W + 'the mini remote: ' + info.pad + ' ' + info.vol);
      ok(info.favs.length === 3 && info.favs[0] === 'Netflix', W + 'the favourites: ' + JSON.stringify(info.favs));
      ok(/\bon\b/.test(info.screen) && info.state === 'On', W + 'the screen and state: ' + info.screen + ' ' + info.state);
      ok(/QE55Q80/.test(info.mdl || ''), W + 'the model line: ' + info.mdl);
      ok(info.sw <= info.w + 1, W + 'the card overflows: ' + info.sw + ' > ' + info.w);
      ok(!/token|[0-9a-f]{64}/i.test(info.text), W + 'a secret on the card');
    }
    const off = await p.locator('#overview-custom .tv-dev').filter({hasText: 'Bedroom TV'}).first().evaluate(c => ({
      tag: (c.querySelector('.dev-band .tag') || {}).textContent, pad: c.querySelectorAll('.tv-pad .tv-k').length, text: c.textContent
    })).catch(() => null);
    // (the desktop pass pairs it: on the phone it is paired)
    if (vw[2] === 'desktop') ok(off && off.tag === 'not paired' && off.pad === 0 && /Pair it in Settings/.test(off.text), W + 'the unpaired TV\'s card: ' + JSON.stringify(off));
    await card.scrollIntoViewIfNeeded();
    await shot(card, vw[2] + '-tile.png');
    if (vw[2] === 'desktop') {
      // a press of the card's volume, and of OK on its pad
      await card.locator('.tv-vol .tv-k[aria-label="Volume up"]').dispatchEvent('pointerdown', {button: 0});
      await card.locator('.tv-vol .tv-k[aria-label="Volume up"]').dispatchEvent('pointerup', {button: 0});
      await card.locator('.tv-pad .ok').dispatchEvent('pointerdown', {button: 0});
      await card.locator('.tv-pad .ok').dispatchEvent('pointerup', {button: 0});
      await wait(600);
      out.said.push('pressed: volup, enter');
      // the whole remote
      await card.locator('.tv-nav .tv-k[aria-label="The whole remote"]').click();
      await p.waitForSelector('#zmodal:not([hidden]) .tv-remote');
      await wait(400);
      const rem = await p.evaluate(() => {
        const r = document.querySelector('#zmodal .tv-remote');
        return {keys: r.querySelectorAll('.tv-k').length, nums: Array.from(r.querySelectorAll('.tv-row3 .tv-k')).map(x => x.textContent).join(''),
                colours: r.querySelectorAll('.tv-colours .tv-k').length, apps: r.querySelectorAll('.tv-fav').length,
                top: (r.querySelector('.tv-st') || {}).textContent};
      });
      ok(rem.keys >= 40 && /123456789/.test(rem.nums) && rem.colours === 4 && rem.apps === 3, W + 'the remote: ' + JSON.stringify(rem));
      ok(/Living room TV · On/.test(rem.top || ''), W + 'the remote\'s state: ' + rem.top);
      await p.locator('#zmodal .tv-remote .tv-k[aria-label="5"]').dispatchEvent('pointerdown', {button: 0});
      await p.locator('#zmodal .tv-remote .tv-k[aria-label="Red"]').dispatchEvent('pointerdown', {button: 0});
      await p.fill('#zmodal .tv-type input', 'Kolja');
      await p.press('#zmodal .tv-type input', 'Enter');
      await wait(600);
      out.said.push('pressed: 5, red, typed');
      await shot(p.locator('#zmodal-box'), 'remote.png');
      await p.evaluate(() => closeZModal());
    }
    // ---- Settings - Devices - TVs
    await p.evaluate(() => { showTab('control'); showControlSection('dev-devices'); });
    await p.waitForSelector('#tv-host .tv-row', {timeout: 15000});
    await wait(800);
    const rows = await p.evaluate(() => Array.from(document.querySelectorAll('#tv-host .tv-row')).map(r => ({
      text: r.textContent, cls: r.className, chips: r.querySelectorAll('.tv-chip').length, favs: r.querySelectorAll('.tv-chip.fav').length,
      btns: Array.from(r.querySelectorAll('.tv-acts .btn')).map(x => x.textContent || x.title)
    })));
    const lr = rows.find(r => /Living room TV/.test(r.text));
    if (ok(lr, W + 'no Living room TV in Settings')) {
      ok(lr.chips === 8 && lr.favs === 3, W + 'the apps and favourites: ' + lr.chips + ' ' + lr.favs);
      ok(/Token\s*set ••/.test(lr.text) && !lr.text.includes(cfg.token), W + 'the token shown: ' + lr.text.slice(0, 300));
      ok(lr.btns.some(x => /Remote/.test(x)) && lr.btns.some(x => /Re-pair/.test(x)), W + 'the buttons: ' + JSON.stringify(lr.btns));
    }
    const br = rows.find(r => /Bedroom TV/.test(r.text));
    if (vw[2] === 'desktop') ok(br && /Not paired/.test(br.text) && br.btns.some(x => /^Pair$/.test(x.trim())), W + 'the unpaired TV in Settings: ' + JSON.stringify(br));
    await shot(p.locator('#tv-card'), vw[2] + '-tvs-card.png');
    if (vw[2] === 'desktop') {
      // a favourite taken off, and back
      await p.locator('#tv-host .tv-row').filter({hasText: 'Living room TV'}).locator('.tv-chip.fav').filter({hasText: 'YouTube'}).click();
      await p.waitForFunction(() => (TV.d.tvs.find(t => t.name === 'Living room TV') || {}).favourites.length === 2, null, {timeout: 8000})
        .then(() => ok(true, ''), () => ok(false, W + 'the favourite not taken off'));
      await p.locator('#tv-host .tv-row').filter({hasText: 'Living room TV'}).locator('.tv-chip').filter({hasText: 'YouTube'}).click();
      await p.waitForFunction(() => (TV.d.tvs.find(t => t.name === 'Living room TV') || {}).favourites.length === 3, null, {timeout: 8000})
        .then(() => ok(true, ''), () => ok(false, W + 'the favourite not put back'));
      // pairing: the TV asks, the page waits
      await p.locator('#tv-host .tv-row').filter({hasText: 'Bedroom TV'}).locator('.tv-acts .btn').filter({hasText: 'Pair'}).click();
      await p.waitForSelector('#zmodal:not([hidden]) .tv-pair');
      await wait(300);
      await shot(p.locator('#zmodal-box'), 'pair-start.png');
      await p.locator('#zmodal-foot .btn').filter({hasText: 'Pair now'}).click();
      await p.waitForSelector('#zmodal .tv-pair-box', {timeout: 8000});
      await wait(2200);
      const pw = await p.evaluate(() => document.querySelector('#zmodal .tv-pair-t b').textContent);
      ok(pw === 'Allow on the TV now…', W + 'the waiting words: ' + pw);
      await shot(p.locator('#zmodal-box'), 'pairing.png');
      // the TV says Allow (the Python side lets it, after a while)
      await p.waitForFunction(() => /Paired/.test((document.querySelector('#zmodal .tv-pair-t b') || {}).textContent || ''), null, {timeout: 30000})
        .then(() => ok(true, ''), () => ok(false, W + 'pairing did not end in Paired'));
      await wait(300);
      await shot(p.locator('#zmodal-box'), 'paired.png');
      await p.evaluate(() => closeZModal());
      // adding: (5.61) which kind of TV first - a Samsung - then the search
      await p.evaluate(() => tvAddDialog());
      await p.click('#zmodal:not([hidden]) .tv-brand-tile[data-brand=samsung]');
      await p.waitForSelector('#zmodal:not([hidden]) .tv-found');
      await wait(4500);
      await shot(p.locator('#zmodal-box'), 'add.png');
      await p.evaluate(() => closeZModal());
      // the deck's permissions dialog has a TVs card
      const dk = await p.evaluate(() => typeof DK_CAPS !== 'undefined' && DK_CAPS.tv && DK_ORDER.indexOf('tv') >= 0);
      ok(dk, W + 'no TVs in the Stream Deck permissions');
      // the editors offer the TV and its actions
      const opts = await p.evaluate(dev => doOptionsFor(STATE.status, dev).map(o => o[0]), cfg.dev);
      ok(opts.indexOf('power:on') >= 0 && opts.indexOf('volume:mute') >= 0 && opts.some(o => /^app:/.test(o)), W + 'the do options: ' + JSON.stringify(opts));
      const tgt = await p.evaluate(dev => targetOptions(STATE.status).some(o => o[0] === dev), cfg.dev);
      ok(tgt, W + 'the TV not among the targets');
    }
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
