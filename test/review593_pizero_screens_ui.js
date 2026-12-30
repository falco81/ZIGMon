// The page half of test/review593_pizero_screens.py: the gateway sheet's Display section (esp32 PROTOCOL.md 26) for a
// Raspberry Pi. (5.93.2) A designer like the Stream Deck's: the screens as live thumbnails, the chosen one drawn as the
// display draws it with the values now; a screen from a template is never empty; a widget dragged from the library onto
// the screen, moved and resized on the grid, its look picked from the gallery with an accent; a screen of X / Y only shows
// a lamp, not "nothing"; the boxes typed into wear the app's face; sent. On a desktop and a phone. Screenshots into
// cfg.shots. Prints {bad, said, checked}.
const { chromium } = require('playwright');
const fs = require('fs');
const cfg = JSON.parse(process.env.H_CFG);
const out = {bad: [], said: [], checked: 0};
const ok = (cond, what) => { out.checked++; if (!cond) out.bad.push(what); return cond; };
const wait = (ms) => new Promise((r) => setTimeout(r, ms));
fs.mkdirSync(cfg.shots, {recursive: true});

const look = () => {
  const s = document.querySelector('#esp-sheet .esp-sh-sec[data-sec="pscreens"]');
  if (!s || s.hidden) return null;
  // how much of a canvas is drawn (not the background)
  const ink = (c, x0, y0, x1, y1) => {
    if (!c) return -1;
    const d = c.getContext('2d').getImageData(0, 0, c.width, c.height).data, W = c.width;
    let n = 0;
    x0 = Math.floor((x0 || 0) * c.width); y0 = Math.floor((y0 || 0) * c.height); x1 = Math.floor((x1 === undefined ? 1 : x1) * c.width); y1 = Math.floor((y1 === undefined ? 1 : y1) * c.height);
    for (let y = y0; y < y1; y += 2) for (let x = x0; x < x1; x += 2) { const i = (y * W + x) * 4; if (Math.abs(d[i] - 13) + Math.abs(d[i + 1] - 17) + Math.abs(d[i + 2] - 23) > 30) n++; }
    return n;
  };
  const stage = s.querySelector('.esp-ps-stage canvas');
  const ins = Array.from(s.querySelectorAll('input.esp-ps-in, textarea.esp-ps-in')).map((i) => {
    const cs = getComputedStyle(i);
    return {bs: cs.borderTopStyle, bg: cs.backgroundColor, fs: parseFloat(cs.fontSize), r: parseFloat(cs.borderTopLeftRadius)};
  });
  return {
    thumbs: s.querySelectorAll('.esp-ps-thumb:not(.esp-ps-add)').length,
    thumbInk: Array.from(s.querySelectorAll('.esp-ps-thumb:not(.esp-ps-add) canvas')).map((c) => ink(c, 0, 0.12)),
    stageInk: ink(stage, 0, 0.12), boxes: s.querySelectorAll('.esp-ps-box').length, auto: s.querySelectorAll('.esp-ps-box.auto').length,
    lib: s.querySelectorAll('.esp-ps-libi').length, looks: s.querySelectorAll('.esp-ps-look').length,
    insp: (s.querySelector('.esp-ps-insp .esp-ps-ih b') || {}).textContent || '',
    facts: Array.from(s.querySelectorAll('.esp-fact')).map((f) => f.querySelector('.k').textContent + '=' + f.querySelector('.v').textContent),
    saveOn: !(s.querySelector('.esp-ps-save') || {disabled: true}).disabled, ins,
    wide: document.documentElement.scrollWidth > window.innerWidth + 1,
    nav: Array.from(document.querySelectorAll('#esp-sheet .esp-sh-nav button')).map((b) => b.textContent),
    sel: ESP_PS.sel, screens: JSON.parse(JSON.stringify(ESP_PS.screens))};
};

(async () => {
  const b = await chromium.launch();
  for (const vw of [[1440, 1000, 'desktop'], [390, 844, 'phone']]) {
    const ctx = await b.newContext({viewport: {width: vw[0], height: vw[1]}, deviceScaleFactor: 2});
    const p = await ctx.newPage();
    const errors = [];
    p.on('pageerror', (e) => errors.push(String(e).slice(0, 300)));
    p.setDefaultTimeout(30000);
    const W = vw[2] + ': ';
    try {
      await p.goto(cfg.base + '/');
      await p.evaluate(async (pw) => fetch('?api=login', {method: 'POST', credentials: 'same-origin',
        headers: {'Content-Type': 'application/json'}, body: JSON.stringify({name: 'owner', password: pw})}), cfg.password);
      await p.goto(cfg.base + '/?r=1');
      await p.waitForFunction(() => window.STATE && STATE.status, null, {timeout: 20000});
      await p.evaluate(() => { showTab('control'); showControlSection('dev-devices'); });
      await p.waitForFunction(() => document.querySelectorAll('#esp-host .esp-gwt').length >= 2, null, {timeout: 20000});
      await p.evaluate((g) => { espGwOpen(g, 'pscreens'); }, cfg.gw);
      await p.waitForFunction(() => document.querySelector('#esp-sheet .esp-ps-stage'), null, {timeout: 20000});
      await wait(700);
      let s = await p.evaluate(look);
      ok(s && s.nav.some((t) => /Display/.test(t)), W + 'the nav has Display: ' + JSON.stringify(s && s.nav));
      ok(s && s.thumbs === (vw[2] === 'desktop' ? 2 : 3) && s.thumbInk.every((n) => n > 150), W + 'the screens (the phone after the desktop\'s template) as drawn thumbnails: ' + JSON.stringify(s && [s.thumbs, s.thumbInk]));
      ok(s && s.stageInk > 2000 && s.boxes === 4, W + 'the first screen drawn with its 4 widgets: ' + JSON.stringify(s && [s.stageInk, s.boxes]));
      ok(s && s.lib >= 16, W + 'the library: ' + JSON.stringify(s && s.lib));
      ok(s && s.facts.some((f) => /^On the gateway=rev \d+, in sync$/.test(f)), W + 'in sync: ' + JSON.stringify(s && s.facts));
      ok(s && s.ins.length >= 1 && s.ins.every((i) => i.bs !== 'inset' && i.bg !== 'rgb(255, 255, 255)' && i.fs >= 12 && i.r > 0),
        W + 'the boxes typed into wear the app\'s face: ' + JSON.stringify(s && s.ins));
      ok(s && !s.wide, W + 'nothing wider than the window');
      await p.evaluate(() => document.querySelector('#esp-sheet .esp-ps-strip').scrollIntoView({block: 'start'}));
      await wait(300);
      await p.screenshot({path: cfg.shots + '/zigmon-' + vw[2] + '-pscreens.png'});
      if (vw[2] === 'desktop') {
        // a new screen from the Overview template: never empty
        await p.evaluate(() => document.querySelector('#esp-sheet .esp-ps-add').click());
        await p.waitForFunction(() => document.querySelectorAll('.esp-ps-tpl').length >= 2, null, {timeout: 5000});
        await wait(300);
        await p.screenshot({path: cfg.shots + '/zigmon-desktop-pscreens-templates.png'});
        await p.evaluate(() => document.querySelector('.esp-ps-tpl[data-k="overview"]').click());
        await wait(400);
        s = await p.evaluate(look);
        ok(s && s.thumbs === 3 && s.sel === 2 && s.screens[2].widgets.length >= 2 && s.stageInk > 1500 && s.saveOn,
          W + 'a screen from the Overview template: ' + JSON.stringify(s && [s.thumbs, s.sel, (s.screens[2] || {}).widgets, s.stageInk]));
        // a ring dragged from the library onto the screen's lower right
        await p.evaluate(() => {
          const scr = ESP_PS.screens[ESP_PS.sel];
          scr.widgets = scr.widgets.filter((w) => w.at[1] < 4);
          document.querySelector('#esp-sheet .esp-ps-thumb.on').click();
        });
        await wait(300);
        const bb = await (await p.$('#esp-sheet .esp-ps-ov')).boundingBox();
        await p.dragAndDrop('#esp-sheet .esp-ps-libi[data-t="ring"]', '#esp-sheet .esp-ps-ov', {targetPosition: {x: bb.width * 0.62, y: bb.height * 0.8}});
        await wait(400);
        s = await p.evaluate(look);
        const ring = s && s.screens[s.sel].widgets.filter((w) => w.type === 'ring')[0];
        ok(ring && ring.at[1] >= 3 && /Ring gauge/.test(s.insp), W + 'a ring dropped on the screen, chosen: ' + JSON.stringify(s && [ring, s.insp]));
        // its item, its look (Neon) and an accent
        await p.evaluate(() => {
          const scr = ESP_PS.screens[ESP_PS.sel], w = scr.widgets.filter((x) => x.type === 'ring')[0];
          w.item = (ESP_PS.d.catalog.filter((it) => /Status LED/.test(it.name))[0] || ESP_PS.d.catalog[0]).id;
          document.querySelector('#esp-sheet .esp-ps-thumb.on').click();
        });
        await wait(300);
        await p.evaluate(() => { const box = Array.from(document.querySelectorAll('#esp-sheet .esp-ps-box')).filter((b2) => /Ring/.test(b2.textContent))[0];
          box.dispatchEvent(new PointerEvent('pointerdown', {bubbles: true, button: 0, clientX: 1, clientY: 1}));
          window.dispatchEvent(new PointerEvent('pointerup', {bubbles: true})); });
        await wait(300);
        s = await p.evaluate(look);
        ok(s && s.looks === 10, W + 'the look gallery: ' + JSON.stringify(s && [s.looks, s.insp]));
        await p.evaluate(() => document.querySelector('#esp-sheet .esp-ps-look[data-look="neon"]').click());
        await wait(250);
        await p.evaluate(() => document.querySelectorAll('#esp-sheet .esp-ps-sw:not(.auto)')[4].click());
        await wait(250);
        s = await p.evaluate(look);
        const ring2 = s.screens[s.sel].widgets.filter((w) => w.type === 'ring')[0];
        ok(ring2 && ring2.style === 'neon' && ring2.accent === '#ffb020', W + 'Neon with an amber accent: ' + JSON.stringify(ring2));
        // moved one cell left by its box, then made a cell wider by its corner
        const before = ring2.at.slice();
        const box = await p.$('#esp-sheet .esp-ps-box.on');
        const b1 = await box.boundingBox();
        const ovb = await (await p.$('#esp-sheet .esp-ps-ov')).boundingBox(), cw = ovb.width * 38 / 240;
        await p.mouse.move(b1.x + b1.width / 2, b1.y + b1.height / 2);
        await p.mouse.down();
        await p.mouse.move(b1.x + b1.width / 2 - cw * 1.1, b1.y + b1.height / 2, {steps: 6});
        await p.mouse.up();
        await wait(300);
        s = await p.evaluate(look);
        let r3 = s.screens[s.sel].widgets.filter((w) => w.type === 'ring')[0];
        ok(r3 && r3.at[0] === Math.max(0, before[0] - 1) && r3.at[1] === before[1], W + 'moved a cell left: ' + JSON.stringify([before, r3 && r3.at]));
        const rz = await p.$('#esp-sheet .esp-ps-box.on .esp-ps-rz');
        const b2 = await rz.boundingBox();
        await p.mouse.move(b2.x + b2.width / 2, b2.y + b2.height / 2);
        await p.mouse.down();
        await p.mouse.move(b2.x + b2.width / 2 + cw * 1.1, b2.y + b2.height / 2, {steps: 6});
        await p.mouse.up();
        await wait(300);
        s = await p.evaluate(look);
        const r4 = s.screens[s.sel].widgets.filter((w) => w.type === 'ring')[0];
        ok(r4 && r4.at[2] === Math.min(6 - r3.at[0], r3.at[2] + 1), W + 'a cell wider: ' + JSON.stringify([r3.at, r4 && r4.at]));
        await p.evaluate(() => document.querySelector('#esp-sheet .esp-ps-stage').scrollIntoView({block: 'center'}));
        await wait(300);
        await p.screenshot({path: cfg.shots + '/zigmon-desktop-pscreens-designer.png'});
        // a screen with only X: a lamp for its item, not an empty screen
        await p.evaluate(() => {
          ESP_PS.screens.push({id: 'xonly', name: 'Lamp', refresh_s: 30, widgets: [], x: {run: (ESP_PS.d.catalog.filter((it) => /Status LED/.test(it.name))[0] || ESP_PS.d.catalog[0]).id, label: 'toggle'}});
          ESP_PS.sel = ESP_PS.screens.length - 1; ESP_PS.wsel = null;
          document.querySelector('#esp-sheet .esp-ps-thumb.on').click();
        });
        await p.evaluate(() => document.querySelectorAll('#esp-sheet .esp-ps-thumb:not(.esp-ps-add)')[ESP_PS.screens.length - 1].click());
        await wait(300);
        s = await p.evaluate(look);
        ok(s && s.auto === 1 && s.stageInk > 1500, W + 'a screen of X only shows a lamp: ' + JSON.stringify(s && [s.auto, s.stageInk]));
        await p.screenshot({path: cfg.shots + '/zigmon-desktop-pscreens-xonly.png'});
        await p.evaluate(() => { ESP_PS.screens.pop(); ESP_PS.sel = 1; document.querySelectorAll('#esp-sheet .esp-ps-thumb')[1].click(); });
        await wait(300);
        // a note on the second screen, from the library, its text typed; then sent
        await p.evaluate(() => document.querySelector('#esp-sheet .esp-ps-libi[data-t="text"]').click());
        await wait(300);
        await p.evaluate(() => { const t = document.querySelector('#esp-sheet .esp-ps-insp textarea'); t.value = 'Feed the cat'; t.dispatchEvent(new Event('input')); });
        await wait(200);
        s = await p.evaluate(look);
        ok(s && s.screens[1].widgets.some((w) => w.text === 'Feed the cat') && s.saveOn, W + 'a note added, Save on');
        await p.evaluate(() => document.querySelector('#esp-sheet .esp-ps-save').click());
        await p.waitForFunction(() => { const f = Array.from(document.querySelectorAll('#esp-sheet .esp-sh-sec[data-sec="pscreens"] .esp-fact .v')).map((x) => x.textContent); return f.some((t) => /rev \d+, in sync|waiting to send/.test(t)) && !ESP_PS.dirty; }, null, {timeout: 15000});
        ok(true, W + 'sent');
      }
      // (5.93.6) the deck editor: a page, a tile set up as a Stream Deck key (item, look, colour, its own name) after the sheet
      // redrew; dragged to another slot; saved with the empty slot before it kept
      await p.evaluate((g) => { espGwOpen(g, 'deck'); }, cfg.gw);
      await p.waitForFunction(() => document.querySelector('#esp-sheet .esp-deck .esp-deck-bar'), null, {timeout: 20000});
      // an empty page to start from: the pages there are removed first
      for (let k = 0; k < 9; k++) {
        const gone = await p.evaluate(() => { const r = Array.from(document.querySelectorAll('#esp-sheet .esp-deck-page .esp-deck-ph button')).filter((x) => /Remove/.test(x.textContent))[0]; if (r) r.click(); return !!r; });
        if (!gone) break;
        await wait(100);
      }
      await p.evaluate(() => Array.from(document.querySelectorAll('#esp-sheet .esp-deck-bar button')).filter((x) => /Add a page/.test(x.textContent))[0].click());
      await p.waitForFunction(() => document.querySelectorAll('#esp-sheet .esp-deck .esp-deck-tile').length >= 6, null, {timeout: 5000});
      await p.evaluate(() => { document.querySelectorAll('#esp-sheet .esp-deck .esp-deck-page')[0].querySelectorAll('.esp-deck-tile')[0].click(); });
      await p.waitForFunction(() => { const z = document.getElementById('zmodal'); return z && !z.hidden && z.querySelector('.esp-deck-li'); }, null, {timeout: 5000});
      await p.evaluate(() => espSheetDraw());   // the sheet redraws while the editor is open
      await wait(200);
      const picked = await p.evaluate(() => { const li = Array.from(document.querySelectorAll('#zmodal .esp-deck-li')).filter((x) => !x.classList.contains('off'))[0];
        li.click(); return li.dataset.id; });
      // (esp32 PROTOCOL.md 25.4) the tile is a Stream Deck key, drawn by the plugin's own code: its Look card as the
      // plugin's property inspector has it - the 60 looks drawn with the item, lit and unlit, the icon, the colours
      // (On / Off), the label, long names, the sizes of each text and element, what is shown
      await p.waitForFunction(() => document.querySelectorAll('#zmodal .esp-deck-look[data-look]').length === 60, null, {timeout: 20000});
      const card = await p.evaluate(() => {
        const z = document.getElementById('zmodal');
        const imgs = Array.from(z.querySelectorAll('.esp-deck-look[data-look] img'));
        return {looks: Array.from(z.querySelectorAll('.esp-deck-look[data-look]')).map((b) => b.dataset.look),
          drawn: imgs.filter((i) => /^data:image\/svg\+xml/.test(i.src) && i.complete && i.naturalWidth === 144).length,
          names: Array.from(z.querySelectorAll('.esp-deck-look[data-look] span')).slice(0, 4).map((x) => x.textContent),
          pair: z.querySelectorAll('.esp-deck-pair figure img').length,
          heads: Array.from(z.querySelectorAll('.esp-deck-h > span:first-child')).map((x) => x.textContent),
          labels: Array.from(z.querySelectorAll('.esp-deck-fl')).map((x) => x.textContent),
          tabs: Array.from(z.querySelectorAll('.esp-deck-seg button')).map((x) => x.textContent),
          swatches: z.querySelectorAll('.esp-deck-sws .esp-ps-sw:not(.auto)').length,
          sizes: Array.from(z.querySelectorAll('.esp-deck-szr')).map((r) => r.dataset.key),
          shown: Array.from(z.querySelectorAll('.esp-deck-chip.tog')).map((c) => c.dataset.key),
          fits: Array.from(z.querySelectorAll('.esp-deck-chip[data-key="nameFit"]')).map((c) => c.textContent),
          key: (z.querySelector('.esp-deck-pvkey') || {}).src || ''};
      });
      ok(card.looks.length === 60 && card.drawn === 60 && card.looks[0] === 'classic' && card.looks.indexOf('glow') === 59,
        W + 'the 60 looks of the plugin, each drawn by its code with the item: ' + JSON.stringify({n: card.looks.length, drawn: card.drawn}));
      ok(card.names.join(',') === 'Classic,Minimal,Big value,Solid fill', W + 'named as in the inspector: ' + card.names);
      ok(card.pair === 2, W + 'lit and unlit side by side');
      ok(['Look', 'Icon', 'Sizes', 'Shown on the key'].every((h) => card.heads.indexOf(h) >= 0), W + 'the Look card\'s groups: ' + JSON.stringify(card.heads));
      ok(card.labels.indexOf('Colours') >= 0 && card.labels.indexOf('Long names') >= 0 && card.labels.some((l) => /Label on the key/.test(l)),
        W + 'colours, the label, long names: ' + JSON.stringify(card.labels));
      ok(card.tabs.some((t) => /On colour/.test(t)) && card.tabs.some((t) => /Off colour/.test(t)) && card.swatches === 24, W + 'On / Off colours, the 24 named ones: ' + JSON.stringify(card));
      ok(card.sizes.indexOf('textName') >= 0 && card.sizes.indexOf('sizeIcon') >= 0 && card.sizes.indexOf('sizeBadges') >= 0, W + 'a size row per text and element: ' + card.sizes);
      ok(card.shown.indexOf('showIcon') >= 0 && card.shown.indexOf('showName') >= 0, W + 'what the key shows: ' + card.shown);
      ok(card.fits.join(',') === 'Shrink to fit,Two lines,One line', W + 'long names: ' + card.fits);
      // a look, a colour, a name of its own, a bigger name, no icon: the key redrawn by the plugin's code each time
      const keyOf = () => p.evaluate(() => (document.querySelector('#zmodal .esp-deck-pvkey') || {}).src || '');
      const k0 = await keyOf();
      await p.evaluate(() => document.querySelector('#zmodal .esp-deck-look[data-look="neon"]').click());
      await wait(150);
      const k1 = await keyOf();
      await p.evaluate(() => Array.from(document.querySelectorAll('#zmodal .esp-deck-sws .esp-ps-sw:not(.auto)'))[3].click());
      await wait(150);
      await p.evaluate(() => { const n = document.querySelector('#zmodal .esp-deck-lab'); n.value = 'Made-up name'; n.dispatchEvent(new Event('change')); });
      await wait(150);
      await p.evaluate(() => document.querySelector('#zmodal .esp-deck-szr[data-key="textName"] button:last-of-type').click());
      await wait(150);
      await p.evaluate(() => document.querySelector('#zmodal .esp-deck-chip.tog[data-key="showIcon"]').click());
      await wait(200);
      const k2 = await keyOf();
      ok(k0 && k1 !== k0 && k2 !== k1 && decodeURIComponent(k2).indexOf('Made-up name') > 0, W + 'the key redrawn with each choice, its own name on it');
      const sel = await p.evaluate(() => ({look: (document.querySelector('#zmodal .esp-deck-look.sel') || {}).dataset.look,
        name: (document.querySelector('#zmodal .esp-deck-szr[data-key="textName"] .pc') || {}).textContent}));
      ok(sel.look === 'neon' && sel.name === '105 %', W + 'Neon chosen, the name at 105 %: ' + JSON.stringify(sel));
      if (vw[2] === 'desktop') {
        await p.screenshot({path: cfg.shots + '/zigmon-desktop-deck-tile-editor.png'});
        const looksEl = await p.$('#zmodal .esp-deck-looks');
        if (looksEl) await looksEl.screenshot({path: cfg.shots + '/zigmon-desktop-deck-looks.png'});
        for (const [i, part] of [[1, 'colours'], [2, 'sizes']]) {
          await p.evaluate((k) => { const r = document.querySelector('#zmodal .esp-deck-ed-r'); r.scrollTop = k === 1 ? document.querySelector('#zmodal .esp-deck-chead').offsetTop - 20 : document.querySelector('#zmodal .esp-deck-sizes').offsetTop - 20; }, i);
          await wait(100);
          await p.screenshot({path: cfg.shots + '/zigmon-desktop-deck-tile-editor-' + part + '.png'});
        }
      }
      // (5.96.3) what a press does, as a Stream Deck key's options: hold to confirm, ignore repeated presses (with its
      // time), and on a switch By hand and a long press for ZIGMon's timer
      const opts0 = await p.evaluate(() => ({opts: Array.from(document.querySelectorAll('#zmodal .esp-deck-sw[data-opt]')).map((x) => x.dataset.opt),
        cap: (espDeckItem(ESP_DECK.pages[0].tiles[0] ? '' : '') || {}).cap}));
      ok(opts0.opts.indexOf('hold') >= 0 && opts0.opts.indexOf('debounce') >= 0, W + 'When pressed: hold to confirm, ignore repeated presses: ' + JSON.stringify(opts0));
      await p.evaluate(() => document.querySelector('#zmodal .esp-deck-sw[data-opt="debounce"]').click());
      await wait(150);
      const dms = await p.evaluate(() => !!document.querySelector('#zmodal input[data-key="debounceMs"]'));
      ok(dms, W + 'its time shown once on');
      await p.evaluate(() => Array.from(document.querySelectorAll('#zmodal-foot button')).filter((x) => /Done/.test(x.textContent))[0].click());
      await wait(300);
      const deb = await p.evaluate(() => JSON.stringify(ESP_DECK.pages[0].tiles[0]));
      ok(/"debounce":true/.test(deb), W + 'Ignore repeated presses kept on the tile: ' + deb);
      let t0 = await p.evaluate(() => ({nm: Array.from(document.querySelectorAll('#esp-sheet .esp-deck .esp-deck-nm')).map((x) => x.textContent),
        slot: JSON.stringify(ESP_DECK.pages[0].tiles[0]), save: !document.querySelector('#esp-sheet .esp-deck-save').disabled}));
      ok(t0.nm.indexOf('Made-up name') >= 0 && /"theme":"neon"/.test(t0.slot) && /"accent":"/.test(t0.slot) && /"textName":105/.test(t0.slot)
        && /"showIcon":false/.test(t0.slot) && t0.save,
        W + 'the tile set up shows at once, Save on: ' + JSON.stringify(t0));
      // dragged from slot 1 to slot 5: slot 1 empty, slot 5 the tile
      await p.evaluate(() => document.querySelector('#esp-sheet .esp-deck-page .esp-deck-screen').scrollIntoView({block: 'center'}));   // both tiles in view
      await p.dragAndDrop('#esp-sheet .esp-deck-page .esp-deck-tile[data-slot="0"]', '#esp-sheet .esp-deck-page .esp-deck-tile[data-slot="4"]');
      await wait(300);
      t0 = await p.evaluate(() => ESP_DECK.pages[0].tiles.map((x) => x ? (x.id || x) : null));
      ok(!t0[0] && t0[4] === picked, W + 'dragged to slot 5: ' + JSON.stringify(t0));
      if (vw[2] === 'desktop') await p.screenshot({path: cfg.shots + '/zigmon-desktop-deck-dragged.png'});
      await p.evaluate(() => document.querySelector('#esp-sheet .esp-deck-save').click());
      await p.waitForFunction(() => !ESP_DECK.dirty && ESP_DECK.d && ESP_DECK.d.pages && ESP_DECK.d.pages[0], null, {timeout: 15000});
      t0 = await p.evaluate(() => ESP_DECK.d.pages[0].tiles.map((x) => x ? (x.id || x) : null));
      ok(t0.length === 5 && !t0[0] && t0[4] === picked, W + 'saved where it was put (four empty slots before it): ' + JSON.stringify(t0));
      // (5.93.5) the Deck section's grants: the Stream Deck's chips and its Permissions dialog, which opens and saves
      await p.evaluate((g) => { espGwOpen(g, 'deck'); }, cfg.gw);
      await p.waitForFunction(() => document.querySelector('#esp-sheet .esp-deck-grants .esp-deck-perm'), null, {timeout: 20000});
      await wait(300);
      const g0 = await p.evaluate(() => Array.from(document.querySelectorAll('#esp-sheet .esp-deck-grants .dk-chip')).map((c) => c.textContent.trim()));
      const had = g0.some((t) => /Switch/.test(t));
      ok(g0.length >= 1, W + 'the grants as the Stream Deck\'s chips: ' + JSON.stringify(g0));
      await p.evaluate(() => document.querySelector('#esp-sheet .esp-deck-grants .esp-deck-perm').click());
      await p.waitForFunction(() => { const z = document.getElementById('zmodal'); return z && !z.hidden && z.querySelector('.dk-caps'); }, null, {timeout: 5000});
      ok(true, W + 'Permissions opens the grants dialog');
      if (vw[2] === 'desktop') await p.screenshot({path: cfg.shots + '/zigmon-desktop-deck-grants.png'});
      await p.evaluate(() => document.querySelector('#zmodal .dk-cap[data-cap="switch"] .dk-cap-sw input').click());
      await p.evaluate(() => Array.from(document.querySelectorAll('#zmodal-foot button')).filter((x) => /Save/.test(x.textContent))[0].click());
      await p.waitForFunction((had) => { const z = document.getElementById('zmodal'); return (!z || z.hidden) && Array.from(document.querySelectorAll('#esp-sheet .esp-deck-grants .dk-chip')).some((c) => /Switch/.test(c.textContent)) !== had; }, had, {timeout: 15000});
      const g1 = await p.evaluate(() => Array.from(document.querySelectorAll('#esp-sheet .esp-deck-grants .dk-chip')).map((c) => c.textContent.trim()));
      ok(g1.some((t) => /Switch/.test(t)) !== had, W + 'saved: Switch turned ' + (had ? 'off' : 'on') + ' on the sheet: ' + JSON.stringify(g1));
      // (5.93.5) "On the gateway" comes to "in sync" by itself once the push is done, though the sheet redraws meanwhile
      await p.waitForFunction(() => Array.from(document.querySelectorAll('#esp-sheet .esp-deck .esp-fact .v')).some((x) => /rev \d+, in sync/.test(x.textContent)), null, {timeout: 20000});
      ok(true, W + 'the Deck section says in sync by itself');
      if (vw[2] === 'desktop') await p.screenshot({path: cfg.shots + '/zigmon-desktop-deck-granted.png'});
      ok(!errors.length, W + 'no page errors: ' + JSON.stringify(errors));
    } catch (e) {
      try { await p.screenshot({path: cfg.shots + '/zigmon-' + vw[2] + '-fail.png'}); } catch (e3) { /* the page went */ }
      let dbg = '';
      try { dbg = await p.evaluate(() => JSON.stringify({chips: Array.from(document.querySelectorAll('#esp-sheet .esp-deck-grants .dk-chip')).map((c) => c.textContent),
        caps: ((ESP_DECK.d || {}).caps || {}).switch, toast: (document.getElementById('toast') || {}).textContent, pages: (ESP_DECK.pages || []).length, sent: (ESP_DECK.d || {}).sent, rev: (ESP_DECK.d || {}).rev, err: (ESP_DECK.d || {}).error, facts: Array.from(document.querySelectorAll('#esp-sheet .esp-deck .esp-fact .v')).map((x) => x.textContent), sec: (document.querySelector('#esp-sheet .esp-sh-nav .on') || {}).textContent})); } catch (e4) { /* */ }
      if (dbg) out.bad.push(W + 'the deck then: ' + dbg);
      let said = '';
      try { said = await p.evaluate(() => { const z = document.getElementById('zmodal'); return z && !z.hidden ? (z.querySelector('.zm-said, .said, .err, .warn') || {}).textContent || z.textContent.slice(-300) : ''; }); } catch (e2) { /* the page went */ }
      out.bad.push(W + String(e).slice(0, 400) + (errors.length ? ' - page errors: ' + JSON.stringify(errors) : '') + (said ? ' - the dialog: ' + said.slice(0, 300) : ''));
    }
    await ctx.close();
  }
  await b.close();
  console.log(JSON.stringify(out));
})();
