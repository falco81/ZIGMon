// The page half of test/review569_click_scroll.py: the Sensors page scrolled down, the TV's keys and
// the locks' buttons pressed again and again while the cards are drawn again under them, at a
// desktop's size and a phone's. Prints one JSON line: {bad: [...], said: [...], checked: n}.
const { chromium } = require('playwright');
const cfg = JSON.parse(process.env.H_CFG);
const wait = ms => new Promise(r => setTimeout(r, ms));
const out = {bad: [], said: [], checked: 0};
const ok = (cond, what) => { out.checked++; if (!cond) out.bad.push(what); return cond; };
const TOL = 2;

// in the page: the element that scrolls the grid (the window on a phone, the tab's frame on a desk)
const setup = () => {
  let e = document.querySelector('#sensor-cards');
  while (e && e !== document.body && e !== document.documentElement) {
    const s = getComputedStyle(e);
    if (/(auto|scroll)/.test(s.overflowY) && e.scrollHeight > e.clientHeight + 1) break;
    e = e.parentElement;
  }
  window.__sc = (!e || e === document.body || e === document.documentElement) ? document.scrollingElement : e;
  window.__y = () => window.__sc.scrollTop;
  window.__middle = (sel) => {
    const c = document.querySelector(sel), sc = window.__sc, r = c.getBoundingClientRect();
    const top = sc === document.scrollingElement ? 0 : sc.getBoundingClientRect().top;
    sc.scrollTop = Math.round(sc.scrollTop + r.top - top - sc.clientHeight / 2 + Math.min(r.height, sc.clientHeight / 2) / 2);
    return sc.scrollTop;
  };
  // a live update drawing every card again (as the ten-second "12 s ago" does), or only some
  window.__redraw = (all) => {
    const host = document.getElementById('sensor-cards');
    // every card's signature moved on (as the ten-second step does): each is built again
    if (all) Object.keys(host._cards || {}).forEach(k => { host._cards[k].sig = 'stale'; });
    forgetSig('sensor-cards');
    renderTab(STATE.tab, STATE.status);
  };
  // the TV's card a different height for a moment: its apps not in yet, then back
  window.__tvShape = (lose) => {
    const t = ((STATE.status.tv || {}).tvs || [])[0];
    if (!t) return;
    if (lose) { t.__fav = t.favourites; t.favourites = []; t.since = (t.since || 0) - 400; }
    else if (t.__fav) { t.favourites = t.__fav; delete t.__fav; }
  };
  window.__lowest = Infinity; window.__highest = -Infinity;
  (window.__sc === document.scrollingElement ? window : window.__sc).addEventListener('scroll', () => {
    window.__lowest = Math.min(window.__lowest, window.__sc.scrollTop); window.__highest = Math.max(window.__highest, window.__sc.scrollTop);
  });
};

async function press(p, phone, sel) {
  const box = await p.evaluate(s => {
    const e = document.querySelector(s);
    if (!e) return null;
    const r = e.getBoundingClientRect();
    return {x: r.x + r.width / 2, y: r.y + r.height / 2};
  }, sel);
  if (!box) return false;
  if (phone) await p.touchscreen.tap(box.x, box.y); else await p.mouse.click(box.x, box.y);
  return true;
}

let b = null;
(async () => {
  b = await chromium.launch();
  for (const vw of [[2000, 1100, 'desktop'], [390, 844, 'phone']]) {
    const phone = vw[2] === 'phone';
    const ctx = await b.newContext({viewport: {width: vw[0], height: vw[1]}, hasTouch: phone, isMobile: phone, colorScheme: 'dark'});
    const p = await ctx.newPage();
    const errors = [];
    p.on('pageerror', e => errors.push(String(e).slice(0, 300)));
    const sent = [];
    p.on('request', r => { if (/api=(tv|esp)-command/.test(r.url())) sent.push([Date.now(), r.url().indexOf('tv-command') >= 0 ? 'tv' : 'esp', r.postData() || '']); });
    p.setDefaultTimeout(15000);
    await p.goto(cfg.base + '/');
    await p.evaluate(async () => fetch('?api=login', {method: 'POST', credentials: 'same-origin',
      headers: {'Content-Type': 'application/json'}, body: JSON.stringify({name: 'owner', password: 'owner pass 12'})}));
    await p.goto(cfg.base + '/index.php#sensors');
    await p.waitForFunction(() => document.querySelector('#sensor-cards .tv-dev .tv-pad') && document.querySelector('#sensor-cards .esp-t-lock')
      && document.querySelectorAll('#sensor-cards > .card').length >= 80, null, {timeout: 20000});
    await wait(1200);
    await p.evaluate(setup);
    const W = vw[2] + ': ';

    // ---- the render of the Sensors page, all of it and one card
    const perf = await p.evaluate(() => {
      const host = document.getElementById('sensor-cards'), all = [], one = [];
      for (let i = 0; i < 12; i++) {
        host._cards = {}; forgetSig('sensor-cards');
        let t0 = performance.now(); renderTab('sensors', STATE.status); void host.offsetHeight; all.push(performance.now() - t0);
        const k = Object.keys(host._cards)[i % 5]; host._cards[k].sig = 'x'; forgetSig('sensor-cards');
        t0 = performance.now(); renderTab('sensors', STATE.status); void host.offsetHeight; one.push(performance.now() - t0);
      }
      const med = a => a.sort((x, y) => x - y)[a.length >> 1];
      return {cards: host.children.length, all: Math.round(med(all) * 10) / 10, one: Math.round(med(one) * 10) / 10};
    });
    out.said.push(W + 'render of the Sensors page (' + perf.cards + ' cards, median of 12): every card ' + perf.all + ' ms, one card ' + perf.one + ' ms');
    out.perf = out.perf || {}; out.perf[vw[2]] = perf;

    // ---- the TV's keys, pressed with the grid drawn again under them
    const keys = ['.tv-pad [data-key=KEY_UP]', '.tv-pad .ok', '.tv-vol [data-key=KEY_VOLUP]', '.tv-vol [data-key=KEY_MUTE]',
                  '.tv-nav [data-key=KEY_HOME]', '.tv-nav [data-key=KEY_RETURN]', '.tv-pad [data-key=KEY_DOWN]', '.tv-nav [data-key=KEY_SOURCE]',
                  '.tv-vol [data-key=KEY_VOLDOWN]', '.tv-pad [data-key=KEY_LEFT]', '.tv-fav'];
    const y0 = await p.evaluate(() => window.__middle('#sensor-cards .tv-dev'));
    ok(y0 > 200, W + 'the page is scrolled down to the TV: ' + y0);
    await wait(200);
    await p.evaluate(() => { window.__lowest = Infinity; window.__highest = -Infinity; });
    let moved = [], lat = [];
    for (let i = 0; i < 22; i++) {
      const k = keys[i % keys.length];
      const before = await p.evaluate(() => window.__y());
      const n0 = sent.length, t0 = Date.now();
      if (!ok(await press(p, phone, '#sensor-cards .tv-dev ' + k), W + 'no ' + k + ' on the TV card')) continue;
      // the live update: every card (i even) or the TV's own (odd), once its height changed (every third)
      await p.evaluate(a => { if (a[1]) window.__tvShape(true); window.__redraw(a[0]); }, [i % 2 === 0, i % 3 === 0]);
      await wait(60);
      await p.evaluate(a => { if (a) { window.__tvShape(false); window.__redraw(false); } }, i % 3 === 0);
      await wait(120);
      if (k !== '.tv-fav' && sent.length > n0) lat.push(sent[n0][0] - t0);
      const after = await p.evaluate(() => window.__y());
      if (Math.abs(after - before) > TOL) {
        moved.push(k + ' ' + before + '->' + after);
        await p.evaluate(() => window.__middle('#sensor-cards .tv-dev'));      // back to where it was, to count the next one
        await wait(100);
      }
    }
    const span = await p.evaluate(() => [window.__lowest, window.__highest]);
    ok(!moved.length, W + 'the page moved under the TV\'s keys: ' + moved.slice(0, 6).join(', '));
    ok(span[0] === Infinity || (Math.abs(span[0] - y0) <= TOL && Math.abs(span[1] - y0) <= TOL),
       W + 'the page moved for a moment under the TV\'s keys: ' + JSON.stringify(span) + ' from ' + y0);
    ok(lat.length >= 10, W + 'the presses did not reach the daemon: ' + lat.length);
    out.said.push(W + 'TV: 22 presses, page moved ' + moved.length + 'x, press to request ' + Math.round(lat.reduce((a, x) => a + x, 0) / Math.max(1, lat.length)) + ' ms on average');

    // the focus a key had is the same key's on the card drawn again
    if (!phone) {
      await wait(450);                                   // the last press is over (a card under it is kept)
      const f = await p.evaluate(() => {
        const k = document.querySelector('#sensor-cards .tv-dev .tv-nav [data-key=KEY_HOME]');
        k.focus({preventScroll: true});
        window.__redraw(true);
        const a = document.activeElement;
        return {key: a && a.dataset ? a.dataset.key : null, fresh: a !== k, inCard: !!(a && a.closest && a.closest('#sensor-cards .tv-dev'))};
      });
      ok(f.key === 'KEY_HOME' && f.fresh && f.inCard, W + 'the focus did not follow the key to the new card: ' + JSON.stringify(f));
    }

    // ---- a key held down while the cards are drawn again: kept, and its repeat stops when let go
    if (!phone) {
      const box = await p.evaluate(() => { const r = document.querySelector('#sensor-cards .tv-dev .tv-vol [data-key=KEY_VOLUP]').getBoundingClientRect(); return {x: r.x + r.width / 2, y: r.y + r.height / 2}; });
      const node0 = await p.evaluateHandle(() => document.querySelector('#sensor-cards .tv-dev'));
      await p.mouse.move(box.x, box.y); await p.mouse.down();
      await p.evaluate(() => window.__redraw(true));
      await wait(700);
      const kept = await p.evaluate(n => n.isConnected, node0);
      await p.mouse.up();
      await wait(300);
      const n1 = sent.length;
      await wait(900);
      ok(kept, W + 'the TV\'s card was drawn again under a held key');
      ok(sent.length === n1, W + 'the volume key kept repeating after it was let go: ' + (sent.length - n1));
      await wait(500);
      const fresh = await p.evaluate(n => !n.isConnected, node0);
      ok(fresh, W + 'the TV\'s card held for the press was not drawn again after it');
    }

    // ---- the locks: Lock, the refresh, Open (asks first: No)
    await wait(300);
    const ly = await p.evaluate(() => window.__middle('#sensor-cards .esp-t-lock'));
    await wait(200);
    await p.evaluate(() => { window.__lowest = Infinity; window.__highest = -Infinity; });
    moved = [];
    const lockBtns = ['.esp-act-lock', '.esp-refresh, [class*=esp-act-refresh]', '.esp-act-unlock', '.esp-act-open'];
    let pressed = 0;
    for (let i = 0; i < 12; i++) {
      const s = lockBtns[i % lockBtns.length];
      const sel = s.split(', ').map(x => '#sensor-cards .esp-t-lock ' + x + ':not([disabled])').join(', ');
      await p.waitForFunction(q => document.querySelector(q), sel, {timeout: 8000}).catch(() => null);
      const before = await p.evaluate(() => window.__y());
      if (!await press(p, phone, sel)) continue;
      pressed++;
      await p.evaluate(a => window.__redraw(a), i % 2 === 0);
      await wait(150);
      const modal = await p.evaluate(() => { const m = document.getElementById('zmodal'); return !!m && !m.hidden; });
      if (modal) {
        await p.evaluate(() => window.__redraw(true));
        const no = '#zmodal-foot .btn:not(.primary)';
        await press(p, phone, no);
        await wait(150);
      }
      const after = await p.evaluate(() => window.__y());
      if (Math.abs(after - before) > TOL) moved.push(s + ' ' + before + '->' + after);
      await wait(250);
    }
    const lspan = await p.evaluate(() => [window.__lowest, window.__highest]);
    ok(pressed >= 8, W + 'the lock\'s buttons were not there to press: ' + pressed);
    ok(!moved.length, W + 'the page moved under the lock\'s buttons: ' + moved.slice(0, 6).join(', '));
    ok(lspan[0] === Infinity || (Math.abs(lspan[0] - ly) <= TOL && Math.abs(lspan[1] - ly) <= TOL),
       W + 'the page moved for a moment under the lock\'s buttons: ' + JSON.stringify(lspan) + ' from ' + ly);
    ok(sent.some(x => x[1] === 'esp'), W + 'no lock command sent');
    out.said.push(W + 'locks: ' + pressed + ' presses, page moved ' + moved.length + 'x');

    // ---- every button of the TV's card and the lock's left with the focus (a click on it, the
    // keyboard), and every card drawn again: the page stays, the focus goes to the same button
    for (const card of ['.tv-dev', '.esp-t-lock']) {
      await wait(450);
      const r = await p.evaluate(async sel => {
        const frames = () => new Promise(res => requestAnimationFrame(() => requestAnimationFrame(() => setTimeout(res, 0))));
        const host = document.getElementById('sensor-cards'), bad = [], lost = [];
        const y0 = window.__middle('#sensor-cards ' + sel);
        const n = document.querySelectorAll('#sensor-cards ' + sel + ' button:not([disabled])').length;
        let tried = 0;
        for (let i = 0; i < n; i++) {
          const btn = document.querySelectorAll('#sensor-cards ' + sel + ' button:not([disabled])')[i];
          if (!btn || !btn.getClientRects().length) continue;      // a mark with nothing to say is hidden
          btn.focus({preventScroll: true});
          if (document.activeElement !== btn) continue;
          tried++;
          const word = btn.getAttribute('aria-label') || btn.textContent.trim();
          window.__redraw(true);
          void host.offsetHeight;
          await frames();
          if (Math.abs(window.__y() - y0) > 2) { bad.push(word + ' ' + y0 + '->' + window.__y()); window.__sc.scrollTop = y0; }
          const a = document.activeElement;
          if (!a || a === document.body || (a.getAttribute('aria-label') || a.textContent.trim()) !== word) lost.push(word);
        }
        if (document.activeElement) document.activeElement.blur();
        return {n: tried, bad: bad, lost: lost};
      }, card);
      ok(r.n >= 3, W + card + ': its buttons: ' + r.n);
      ok(!r.bad.length, W + card + ': the page moved when the card was drawn again under a focused button: ' + r.bad.slice(0, 5).join(', '));
      ok(!r.lost.length, W + card + ': the focus was lost with the card drawn again: ' + r.lost.slice(0, 5).join(', '));
      out.said.push(W + card + ': ' + r.n + ' focused buttons, the page moved ' + r.bad.length + 'x, the focus lost ' + r.lost.length + 'x');
    }

    // ---- live updates still come: a temperature reported now is on its card
    const live = await p.evaluate(async () => {
      const g = () => Array.from(document.querySelectorAll('#sensor-cards > .card .reading .v')).map(x => x.textContent).join('|');
      const was = g();
      await new Promise(r => setTimeout(r, 3000));
      return {changed: g() !== was, cards: document.querySelectorAll('#sensor-cards > .card').length};
    });
    ok(live.cards >= 80 && live.changed, W + 'the live updates: ' + JSON.stringify(live));
    ok(!errors.length, W + 'page errors: ' + errors.slice(0, 3).join(' | '));
    await ctx.close();
  }
  await b.close();
  console.log(JSON.stringify(out));
})().catch(e => { out.bad.push('the script: ' + String(e && e.stack || e).slice(0, 600)); console.log(JSON.stringify(out)); if (b) b.close(); });
