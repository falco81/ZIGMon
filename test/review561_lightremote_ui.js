// The page half of test/review561_lightremote.py: a lamp of the Light remotes module on the Overview - its
// switch, brightness, colour temperature, colour, its own keys and the "assumed" tag; a BLE lamp without
// colour - at a desktop's width and a phone's, a screenshot of each into cfg.shots.
// Prints one JSON line: {bad: [...], said: [...], checked: n}.
const { chromium } = require('playwright');
const fs = require('fs');
const cfg = JSON.parse(process.env.H_CFG);
const wait = ms => new Promise(r => setTimeout(r, ms));
const out = {bad: [], said: [], checked: 0};
const ok = (cond, what) => { out.checked++; if (!cond) out.bad.push(what); return cond; };
fs.mkdirSync(cfg.shots, {recursive: true});
// a page that never settles still reports what it found
setTimeout(() => { out.bad.push('the page script took over 5 minutes'); console.log(JSON.stringify(out)); process.exit(0); }, 300000).unref();
(async () => {
  const b = await chromium.launch();
  for (const vw of [[1440, 1400, 'desktop'], [390, 1500, 'phone']]) {
    const ctx = await b.newContext({viewport: {width: vw[0], height: vw[1]}, colorScheme: 'dark'});
    const p = await ctx.newPage();
    const errors = [];
    p.on('pageerror', e => errors.push(String(e).slice(0, 300)));
    p.setDefaultTimeout(20000);
    const W = vw[2] + ': ';
    await p.goto(cfg.base + '/');
    await p.evaluate(async () => fetch('?api=login', {method: 'POST', credentials: 'same-origin',
      headers: {'Content-Type': 'application/json'}, body: JSON.stringify({name: 'owner', password: 'owner pass 12'})}));
    await p.goto(cfg.base + '/');
    await p.waitForFunction(() => window.STATE && STATE.status && (STATE.status.esp || {}).entities, null, {timeout: 20000});
    await p.evaluate(ids => { showTab('overview'); saveOverviewLayout(overviewLayoutIds(STATE.status).filter(x => ids.indexOf(x) < 0).concat(ids)); }, [cfg.sofa, cfg.bed]);
    await p.waitForSelector('#overview-custom .esp-dev[data-esp="' + cfg.sofa + '"] .esp-light', {timeout: 20000});
    await wait(600);
    // (5.62) a card is drawn again only when something it shows changes: the gateway answering its long poll
    // (every second here) is not that - it rebuilt every gateway thing's card with every poll, a slider being
    // dragged went with it
    await p.waitForFunction(id => {         // the commands sent before have ended (their "asked" is part of the card)
      const e = (STATE.status.esp.entities || []).find(x => x.id === id);
      return e && !e.busy && !Object.keys(e.asked || {}).length;
    }, cfg.sofa, {timeout: 20000}).catch(() => {});
    await wait(500);
    const steady = await p.evaluate(async id => {
      const flat = (o, pre, acc) => { if (o && typeof o === 'object') { for (const k in o) flat(o[k], pre + '.' + k, acc); } else acc[pre] = o; return acc; };
      const first = OVERVIEW_CARDS[id] && OVERVIEW_CARDS[id].node;
      let swaps = 0, node = first, sig = OVERVIEW_CARDS[id] && OVERVIEW_CARDS[id].sig;
      const why = [];
      for (let i = 0; i < 24; i++) {
        await new Promise(r => setTimeout(r, 250));
        const c = OVERVIEW_CARDS[id];
        if (c && c.node !== node) {
          node = c.node;
          const a = flat(JSON.parse(sig), '', {}), b2 = flat(JSON.parse(c.sig), '', {});
          // the minute is in every card's signature (its ages are shown to the minute): that one is meant
          const ks = Object.keys(Object.assign({}, a, b2)).filter(k => a[k] !== b2[k] && k !== '.2');
          if (ks.length) { swaps++; why.push(ks.slice(0, 6).map(k => k + ' ' + a[k] + ' -> ' + b2[k]).join(', ')); }
          sig = c.sig;
        }
      }
      return {swaps, why, there: !!first && document.body.contains(node)};
    }, cfg.sofa);
    ok(steady.there && steady.swaps === 0, W + 'the Sofa card was drawn again ' + steady.swaps + ' times in 6 s with nothing changed: ' + steady.why.join(' | '));
    const card = await p.evaluate(ids => ids.map(id => {
      const c = document.querySelector('#overview-custom .esp-dev[data-esp="' + id + '"]');
      if (!c) return null;
      return {cls: c.className, main: (c.querySelector('.reading.esp-v .v') || {}).textContent,
              sw: !!c.querySelector('.esp-light-top input[type=checkbox]'),
              ranges: c.querySelectorAll('.esp-light input[type=range]').length, color: !!c.querySelector('.esp-light input[type=color]'),
              ct: !!c.querySelector('.esp-light-ct'), keys: Array.from(c.querySelectorAll('.esp-light-keys button')).map(x => x.textContent),
              assumed: !!c.querySelector('.esp-assumed'), w: c.getBoundingClientRect().width,
              over: Array.from(c.querySelectorAll('*')).some(x => x.getBoundingClientRect().right > c.getBoundingClientRect().right + 1)};
    }), [cfg.sofa, cfg.bed]);
    const sofa = card[0] || {}, bed = card[1] || {};
    ok(/esp-t-light/.test(sofa.cls || '') && sofa.sw && sofa.ranges === 2 && sofa.color && sofa.ct && sofa.assumed,
       W + 'the Sofa card: ' + JSON.stringify(sofa));
    ok(/^(70|35)/.test(sofa.main || ''), W + 'its brightness as the reading: ' + sofa.main);
    ok(['Night', 'White', 'Full', 'Half'].every(k => (sofa.keys || []).indexOf(k) >= 0), W + 'its keys: ' + JSON.stringify(sofa.keys));
    ok(bed && bed.ranges === 2 && !bed.color && (bed.keys || []).indexOf('White') < 0, W + 'the BLE lamp\'s card: ' + JSON.stringify(bed));
    ok(!sofa.over && !bed.over, W + 'something sticks out of a card');
    for (const [name, id] of [['light-card', cfg.sofa], ['ble-lamp-card', cfg.bed]]) {
      // a locator, found again for each step (a card drawn again in between is not an error of the page)
      const loc = p.locator('#overview-custom .esp-dev[data-esp="' + id + '"]');
      if (ok(await loc.count() === 1, W + 'no card for ' + name)) {
        await loc.scrollIntoViewIfNeeded(); await loc.screenshot({path: cfg.shots + '/' + vw[2] + '-' + name + '.png'});
      }
    }
    if (vw[2] === 'desktop') {
      // the brightness slider sends set:brightness=<n>
      const sl = p.locator('#overview-custom .esp-dev[data-esp="' + cfg.sofa + '"] .esp-light-row:not(.esp-light-ct) input[type=range]');
      await sl.evaluate(r => { r.value = 35; r.dispatchEvent(new Event('change')); });
      await wait(400);
      const pin = await p.$('#zmodal .btn.primary, #pinbox button');
      if (pin) await pin.click().catch(() => {});
      const got = await p.waitForFunction(id => {
        const e = (STATE.status.esp.entities || []).find(x => x.id === id);
        return e && e.values && e.values.brightness === 35;
      }, cfg.sofa, {timeout: 12000}).then(() => true).catch(() => false);
      ok(got, W + 'the slider did not set the brightness');
    }
    ok(errors.length === 0, W + 'page errors: ' + errors.join(' | '));
    await ctx.close();
  }
  await b.close();
  console.log(JSON.stringify(out));
})().catch(e => { out.bad.push('the script: ' + String(e).slice(0, 400)); console.log(JSON.stringify(out)); process.exit(0); });
