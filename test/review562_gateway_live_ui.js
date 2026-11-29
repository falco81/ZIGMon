// The page half of test/review562_gateway_live.py: the gateway's module pages (GPIO, I2C sensors, 1-Wire, local
// rules) while their poll runs. Prints one JSON line: {bad: [...], checked: n}.
const { chromium } = require('playwright');
const fs = require('fs');
const cfg = JSON.parse(process.env.H_CFG);
const out = {bad: [], checked: 0};
const ok = (cond, what) => { out.checked++; if (!cond) out.bad.push(what); return cond; };
fs.mkdirSync(cfg.shots, {recursive: true});

// marks the settings card and every live card, so a later look can tell which were drawn again
const mark = (title) => {
  // (the module's switch is the bar at the top: the settings card is the one with the module's title)
  const card = Array.from(document.querySelectorAll('.card')).find((c) => { const t = c.querySelector(':scope > h2'); return !!t && t.textContent.trim() === title; });
  if (card) card.__mark = 'settings';
  const cards = Array.from(document.querySelectorAll('#app .card.ent, #app .item.rule13'));
  cards.forEach((c, i) => { c.__mark = 'live' + i; });
  window.__minute = Math.floor(Date.now() / 60000);
  return {settings: !!card, live: cards.length};
};
const marks = (title) => {
  // (the module's switch is the bar at the top: the settings card is the one with the module's title)
  const card = Array.from(document.querySelectorAll('.card')).find((c) => { const t = c.querySelector(':scope > h2'); return !!t && t.textContent.trim() === title; });
  const cards = Array.from(document.querySelectorAll('#app .card.ent, #app .item.rule13'));
  return {settings: card ? card.__mark || null : 'gone', live: cards.map((c) => c.__mark || null),
    subs: cards.map((c) => c.textContent), sameMinute: window.__minute === Math.floor(Date.now() / 60000)};
};
// selects the name of the n-th live card (a reader copying it), with no control focused
const selectName = (n) => {
  if (document.activeElement && document.activeElement.blur) document.activeElement.blur();
  const c = document.querySelectorAll('#app .card.ent .ent-name, #app .item.rule13 .t')[n];
  if (!c) return '';
  const r = document.createRange();
  r.selectNodeContents(c);
  const s = window.getSelection();
  s.removeAllRanges();
  s.addRange(r);
  return s.toString();
};

// A card's key holds the minute ("3 min ago" moves): mark only once a poll has run in this minute, so the cards
// marked are the minute's own (a check that crosses into the next minute is skipped: sameMinute). Right after a
// selection (busy): the page skipped its polls while it was there, so one poll interval first - a minute that
// turned under the selection is drawn by the next poll, not after the mark.
async function freshMinute(p, poll, busy) {
  if (busy) await p.waitForTimeout(poll + 600);
  const s = await p.evaluate(() => { const d = new Date(); return d.getSeconds() + d.getMilliseconds() / 1000; });
  const need = poll / 1000 + 1.5;
  if (s < need) await p.waitForTimeout(Math.round((need - s) * 1000) + 200);
}

async function open(b, vw, hash, wait) {
  const ctx = await b.newContext({viewport: {width: vw[0], height: vw[1]}, colorScheme: 'dark'});
  const p = await ctx.newPage();
  const errors = [];
  p.on('pageerror', (e) => errors.push(String(e).slice(0, 300)));
  await p.goto('http://127.0.0.1:' + cfg.port + '/' + hash);
  try { await p.waitForSelector(wait, {timeout: 15000}); } catch (e) { ok(false, vw[2] + ' ' + hash + ': no ' + wait); }
  await p.waitForTimeout(1500);   // the rules' entity names arrive and the page is drawn with them
  return {ctx, p, errors};
}

const PAGES = [
  // hash, the settings card's title, a field of it to type into (or none), the poll (ms), the live card to change
  {hash: '#/m/gpio', title: 'GPIO', field: null, poll: 2000, change: 'gpio.relay_1'},
  {hash: '#/m/i2c', title: 'I2C bus', field: 'sda', poll: 5000},
  {hash: '#/m/onewire', title: '1-Wire', field: 'pin', poll: 5000},
  {hash: '#/m/localrules', title: 'Local rules', field: 'offline_s', poll: 5000, change: 'rule'},
];

(async () => {
  const b = await chromium.launch();
  for (const vw of [[1440, 1000, 'desktop'], [390, 860, 'phone']]) {
    for (const pg of PAGES) {
      const W = (s) => vw[2] + ' ' + pg.hash + ': ' + s;
      const {ctx, p, errors} = await open(b, vw, pg.hash, '#app .card.ent, #app .item.rule13');
      const m = await p.evaluate(mark, pg.title);
      ok(m.settings && m.live > 0, W('the settings card and the live cards: ' + JSON.stringify(m)));
      // ---- typing into the settings card: two polls later the text and the element are still there ----
      if (pg.field) {
        const sel = pg.title;
        const input = await p.evaluateHandle(({sel}) => {
          const card = Array.from(document.querySelectorAll('.card')).find((c) => { const t = c.querySelector(':scope > h2'); return !!t && t.textContent.trim() === sel; });
          return Array.from(card.querySelectorAll('input:not([type=checkbox]), select')).find((x) => x.tagName === 'INPUT');
        }, {sel});
        await input.asElement().click({clickCount: 3});
        await p.keyboard.type('17');
        await p.waitForTimeout(pg.poll * 2 + 600);
        let r = await p.evaluate(({sel}) => {
          const card = Array.from(document.querySelectorAll('.card')).find((c) => { const t = c.querySelector(':scope > h2'); return !!t && t.textContent.trim() === sel; });
          const i = Array.from(card.querySelectorAll('input:not([type=checkbox])'))[0];
          return {v: i && i.value, same: card.__mark === 'settings', focused: document.activeElement === i};
        }, {sel});
        ok(r.v === '17' && r.same && r.focused, W('typing through two polls: ' + JSON.stringify(r)));
        // ... and once the field is left (no save yet): still the user's text
        await p.evaluate(() => document.activeElement.blur());
        await p.waitForTimeout(pg.poll * 2 + 600);
        r = await p.evaluate(({sel}) => {
          const card = Array.from(document.querySelectorAll('.card')).find((c) => { const t = c.querySelector(':scope > h2'); return !!t && t.textContent.trim() === sel; });
          const i = Array.from(card.querySelectorAll('input:not([type=checkbox])'))[0];
          return {v: i && i.value, same: card.__mark === 'settings'};
        }, {sel});
        ok(r.v === '17' && r.same, W('the typed text after leaving the field: ' + JSON.stringify(r)));
      }
      // ---- a selection in a live card survives the polls ----
      await freshMinute(p, pg.poll);
      await p.evaluate(mark, pg.title);
      const picked = await p.evaluate(selectName, 0);
      ok(picked.length > 0, W('nothing to select'));
      await p.waitForTimeout(pg.poll * 2 + 600);
      const kept = await p.evaluate(() => window.getSelection().toString());
      ok(kept === picked, W('the selection "' + picked + '" became "' + kept + '"'));
      let after = await p.evaluate(marks, pg.title);
      ok(after.settings === 'settings', W('the settings card was drawn again by a poll'));
      ok(after.live[0] === 'live0', W('the selected card was drawn again under the selection'));
      if (after.sameMinute) ok(after.live.every((x, i) => x === 'live' + i), W('cards drawn again with nothing changed: ' + JSON.stringify(after.live)));
      await p.evaluate(() => window.getSelection().removeAllRanges());
      // ---- a change of state draws that card again, and only that one ----
      if (pg.change) {
        await freshMinute(p, pg.poll, true);   // (after the selection above)
        await p.evaluate(mark, pg.title);
        const idx = pg.change === 'rule' ? 0 : after.subs.findIndex((t) => t.includes(pg.change));
        const toggleOf = (i) => {
          const c = document.querySelectorAll('#app .card.ent, #app .item.rule13')[i];
          const t = c && c.querySelector('input.toggle');
          return t ? t.checked : null;
        };
        const was = await p.evaluate(toggleOf, idx);   // (the mock is shared: the desktop's run switched it already)
        await p.click((pg.change === 'rule' ? '#app .item.rule13' : '#app .card.ent') + ' >> nth=' + idx + ' >> input.toggle');
        await p.evaluate(() => document.activeElement && document.activeElement.blur());
        await p.waitForTimeout(pg.poll * 2 + 2500);
        after = await p.evaluate(marks, pg.title);
        ok(idx >= 0 && after.live[idx] === null, W('the card of the changed state was not drawn again: ' + JSON.stringify(after.live)));
        ok(after.settings === 'settings', W('the settings card was drawn again after a command'));
        if (after.sameMinute) ok(after.live.every((x, i) => i === idx || x === 'live' + i), W('other cards drawn again: ' + JSON.stringify(after.live)));
        const now = await p.evaluate(toggleOf, idx);
        ok(typeof was === 'boolean' && now === !was, W('the new card shows the new state: ' + was + ' -> ' + now));
      }
      // ---- the rule editor keeps its text while it is open ----
      if (pg.change === 'rule') {
        await p.click('text=Add a rule');
        await p.waitForSelector('#sheet:not([hidden]) input');
        const nameIn = await p.$('#sheet input:not([type=checkbox])');
        await nameIn.click();
        await p.keyboard.type('Porch light at dusk');
        await p.waitForTimeout(pg.poll * 2 + 600);
        const v = await p.evaluate(() => { const i = document.querySelector('#sheet input:not([type=checkbox])'); return i && i.value; });
        ok(v === 'Porch light at dusk', W('the rule editor lost its text: ' + v));
        await p.keyboard.press('Escape');
      }
      ok(!errors.length, W(errors.join(' | ')));
      await p.screenshot({path: cfg.shots + '/' + vw[2] + '-' + pg.hash.replace(/\W+/g, '-') + '.png'});
      await ctx.close();
    }
  }
  await b.close();
  console.log(JSON.stringify(out));
})().catch((e) => { out.bad.push('crashed: ' + String(e).slice(0, 500)); console.log(JSON.stringify(out)); });
