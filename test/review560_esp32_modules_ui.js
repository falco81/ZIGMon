// The page half of test/review560_esp32_modules.py: the module switches in Settings → Devices, the
// Configure dialog's module sections (the switch first, the lists of objects and of words), the
// air conditioner's card and a BLE thermometer's card with its history - at a desktop's width and a
// phone's, a screenshot of each into cfg.shots. Prints one JSON line: {bad: [...], said: [...], checked: n}.
const { chromium } = require('playwright');
const fs = require('fs');
const cfg = JSON.parse(process.env.H_CFG);
const wait = ms => new Promise(r => setTimeout(r, ms));
const out = {bad: [], said: [], checked: 0};
const ok = (cond, what) => { out.checked++; if (!cond) out.bad.push(what); return cond; };
fs.mkdirSync(cfg.shots, {recursive: true});
(async () => {
  const b = await chromium.launch();
  for (const vw of [[1440, 1400, 'desktop'], [390, 1500, 'phone']]) {
    const ctx = await b.newContext({viewport: {width: vw[0], height: vw[1]}, colorScheme: 'dark'});
    const p = await ctx.newPage();
    const errors = [];
    p.on('pageerror', e => errors.push(String(e).slice(0, 300)));
    p.setDefaultTimeout(20000);
    const W = vw[2] + ': ';
    const shot = async (name, sel) => {
      const path = cfg.shots + '/' + vw[2] + '-' + name + '.png';
      for (let tries = 3; tries > 0; tries--) {
        try {
          // a card drawn again under the camera (a status came in) is looked for again
          if (sel) { const e = await p.$(sel); if (e) { await e.scrollIntoViewIfNeeded(); await e.screenshot({path}); return; } out.said.push('shot ' + name + ': no ' + sel); }
          await p.screenshot({path});
          return;
        } catch (e) { if (tries === 1) out.said.push('shot ' + name + ': ' + String(e).slice(0, 160)); else await wait(400); }
      }
    };
    const unstick = () => p.evaluate(() => Array.from(document.querySelectorAll('body *')).forEach(x => {
      const c = getComputedStyle(x).position;
      if ((c === 'sticky' || c === 'fixed') && !x.closest('#zmodal') && x.id !== 'toast') x.style.position = 'static';
    }));
    await p.goto(cfg.base + '/');
    await p.evaluate(async () => fetch('?api=login', {method: 'POST', credentials: 'same-origin',
      headers: {'Content-Type': 'application/json'}, body: JSON.stringify({name: 'owner', password: 'owner pass 12'})}));
    await p.goto(cfg.base + '/');
    await p.waitForFunction(() => window.STATE && STATE.status && (STATE.status.esp || {}).entities, null, {timeout: 20000});

    // ---- 1. the tree: every module with its switch, its name and what it is for
    await p.evaluate(() => { showTab('control'); showControlSection('dev-devices'); });
    await p.waitForSelector('#esp-host .esp-gw .esp-mod-sec', {timeout: 20000});
    await unstick();
    await wait(500);
    const tree = await p.evaluate(gw => {
      const card = Array.from(document.querySelectorAll('#esp-host .esp-gw')).filter(c => c.textContent.indexOf('Hall') >= 0)[0];
      return Array.from(card.querySelectorAll('.esp-mod-sec')).map(s => ({
        id: s.dataset.module, off: s.classList.contains('esp-mod-off'),
        sw: !!s.querySelector('.esp-mod-sw input[type=checkbox]'), on: (s.querySelector('.esp-mod-sw input') || {}).checked,
        st: (s.querySelector('.esp-mod-st') || {}).textContent, sub: (s.querySelector('.esp-mod-sub') || {}).textContent || '',
        name: (s.querySelector('.section-name') || {}).textContent}));
    }, cfg.hall);
    const byId = {}; tree.forEach(t => { byId[t.id] = t; });
    ['yeelock', 'led', 'blesense', 'blepresence', 'ir', 'rf433'].forEach(m => ok(byId[m] && byId[m].sw, W + 'no switch for ' + m + ': ' + JSON.stringify(byId[m])));
    ok(byId.blesense && byId.blesense.on === true && byId.blesense.st === 'on' && /Bluetooth/.test(byId.blesense.sub), W + 'blesense in the tree: ' + JSON.stringify(byId.blesense));
    ok(byId.ir && byId.ir.name === 'Infrared' && /infrared|IR/i.test(byId.ir.sub), W + 'ir in the tree: ' + JSON.stringify(byId.ir));
    if (vw[2] === 'desktop') {
      // switched off from the tree, then on again: its devices kept while it is off
      await p.click('#esp-host .esp-mod-sec[data-module="rf433"] .esp-mod-sw .sw');
      let s1 = null;
      for (let i = 0; i < 40 && !(s1 && s1.off); i++) {
        await wait(250);
        s1 = await p.evaluate(() => { const s = document.querySelector('#esp-host .esp-mod-sec[data-module="rf433"]');
          return s && {off: s.classList.contains('esp-mod-off'), count: (s.querySelector('.section-count') || {}).textContent,
                       note: (s.querySelector('.esp-mod-offnote') || {}).textContent || '', kept: s.querySelectorAll('.esp-ent.kept').length}; });
      }
      ok(s1 && s1.off && /kept while off/.test(s1.count) && s1.kept >= 2 && /Switched off/.test(s1.note), W + 'rf433 off from the tree: ' + JSON.stringify(s1));
      await p.evaluate(() => { const s = document.querySelector('#esp-host .esp-mod-sec[data-module="rf433"]'); if (s && !s.classList.contains('open')) s.querySelector('.section-head').click(); });
      await wait(300);
      await shot('tree-module-off', '#esp-host .esp-mod-sec[data-module="rf433"]');
      await p.click('#esp-host .esp-mod-sec[data-module="rf433"] .esp-mod-sw .sw');
      let s2 = null;
      for (let i = 0; i < 40 && !(s2 && s2.on); i++) {
        await wait(250);
        s2 = await p.evaluate(() => { const s = document.querySelector('#esp-host .esp-mod-sec[data-module="rf433"]');
          return s && {on: !s.classList.contains('esp-mod-off'), ents: s.querySelectorAll('.esp-ent:not(.gone)').length}; });
      }
      ok(s2 && s2.on && s2.ents >= 2, W + 'rf433 on again from the tree: ' + JSON.stringify(s2));
    }
    const clip = await p.evaluate(() => {
      const c = Array.from(document.querySelectorAll('#esp-host .esp-gw')).filter(x => x.textContent.indexOf('Hall') >= 0)[0];
      const m = c.querySelector('.esp-mods'); m.scrollIntoView({block: 'start'}); window.scrollBy(0, -10);
      const a = m.getBoundingClientRect();
      return {x: a.left - 6, y: a.top - 6, width: a.width + 12, height: Math.min(a.height + 12, 1350)};
    });
    try { await p.screenshot({path: cfg.shots + '/' + vw[2] + '-tree-modules.png', clip: {x: Math.max(0, clip.x), y: Math.max(0, clip.y), width: clip.width, height: clip.height}}); }
    catch (e) { out.said.push('tree-modules: ' + String(e).slice(0, 160)); }

    // ---- 2. the Configure dialog: the switch first, the lists
    await p.evaluate(() => { const c = Array.from(document.querySelectorAll('#esp-host .esp-gw')).filter(x => x.textContent.indexOf('Hall') >= 0)[0]; c.querySelector('.esp-cfg-btn').click(); });
    await p.waitForSelector('#zmodal-body .espcfg-tab[data-tab="blesense"]', {timeout: 20000});
    await p.click('#zmodal-body .espcfg-tab[data-tab="blesense"]');
    await wait(300);
    const sec = await p.evaluate(() => {
      const g = document.querySelector('#zmodal-body .espcfg-grid');
      const first = g.firstElementChild;
      return {first: first.dataset.key, banner: first.classList.contains('espcfg-enabled'), on: first.classList.contains('on'),
              title: (first.querySelector('.espcfg-en-t b') || {}).textContent, items: g.querySelectorAll('.espcfg-obj').length,
              names: Array.from(g.querySelectorAll('.espcfg-obj input[data-field="name"]')).map(i => i.value),
              add: !!g.querySelector('.espcfg-obj-add'), kinds: g.querySelectorAll('.espcfg-obj select').length};
    });
    ok(sec.first === 'enabled' && sec.banner && sec.on && /BLE sensors is on/.test(sec.title || ''), W + 'the switch first: ' + JSON.stringify(sec));
    // (the phone sees the list the desktop saved: Cellar added)
    const want = vw[2] === 'desktop' ? 'Living room|Kids room' : 'Living room|Kids room|Cellar';
    ok(sec.names.join('|') === want && sec.items === sec.names.length && sec.add && sec.kinds === sec.items, W + 'the sensors list: ' + JSON.stringify(sec));
    await p.click('#zmodal-body .espcfg-obj-add');
    await wait(150);
    await p.fill('#zmodal-body .espcfg-obj.new input[data-field="name"]', 'Cellar');
    await p.fill('#zmodal-body .espcfg-obj.new input[data-field="mac"]', 'a4:c1:38:de:ad:01');
    await wait(150);
    const sv = await p.evaluate(() => { const b = Array.from(document.querySelectorAll('#zmodal-body .espcfg-bar .btn.primary')).pop(); return {dis: b.disabled, t: b.textContent}; });
    ok(!sv.dis && /\(1\)/.test(sv.t), W + 'Save after an item was added: ' + JSON.stringify(sv));
    await shot('configure-sensors', '#zmodal-box');
    if (vw[2] === 'desktop') {
      const btn = await p.$('#zmodal-body .espcfg-bar .btn.primary:last-child');
      await btn.click();
      let saved = null;
      for (let i = 0; i < 40 && !(saved && saved.n === 3 && !saved.fresh); i++) {
        await wait(250);
        saved = await p.evaluate(() => ({n: document.querySelectorAll('#zmodal-body .espcfg-obj').length,
                                         fresh: document.querySelectorAll('#zmodal-body .espcfg-obj.new').length}));
      }
      ok(saved && saved.n === 3 && !saved.fresh, W + 'the list as the gateway keeps it after Save: ' + JSON.stringify(saved));
      out.said.push('saved the sensors list from the page');
    } else {
      // the new one taken out again: nothing to save
      await p.click('#zmodal-body .espcfg-obj.new .espcfg-obj-rm');
      await wait(150);
      const sv2 = await p.evaluate(() => Array.from(document.querySelectorAll('#zmodal-body .espcfg-bar .btn.primary')).pop().disabled);
      ok(sv2, W + 'Save still on after the new item was removed');
    }
    // the learned buttons: read-only code, no Add
    await p.click('#zmodal-body .espcfg-tab[data-tab="ir"]');
    await wait(300);
    const ir = await p.evaluate(() => {
      const f = document.querySelector('#zmodal-body .espcfg-f[data-key="buttons"]');
      const acs = document.querySelector('#zmodal-body .espcfg-f[data-key="acs"]');
      return {ro: Array.from(f.querySelectorAll('.espcfg-obj-ro')).map(x => x.textContent), add: !!f.querySelector('.espcfg-obj-add'),
              acs: acs ? acs.querySelectorAll('.espcfg-obj').length : -1, sw: (document.querySelector('#zmodal-body .espcfg-enabled b') || {}).textContent};
    });
    ok(ir.ro.join('|') === 'NEC|0x20DF10EF' && !ir.add && ir.acs === 1 && /Infrared is on/.test(ir.sw || ''), W + 'the IR section: ' + JSON.stringify(ir));
    await shot('configure-ir', '#zmodal-box');
    // a list of words, as chips (the NTP servers)
    await p.click('#zmodal-body .espcfg-tab[data-tab="time"]');
    await wait(200);
    const chips = await p.evaluate(() => Array.from(document.querySelectorAll('#zmodal-body .espcfg-chip span')).map(x => x.textContent));
    ok(chips.join('|') === 'a.pool|b.pool', W + 'the NTP servers as chips: ' + chips);
    await p.evaluate(() => closeZModal());

    // ---- 3. the cards: the air conditioner, a BLE thermometer
    await p.evaluate(ids => { showTab('overview'); saveOverviewLayout(overviewLayoutIds(STATE.status).filter(x => ids.indexOf(x) < 0).concat(ids)); }, [cfg.ac, cfg.living]);
    await wait(1500);
    await unstick();
    const ac = await p.evaluate(id => {
      const c = document.querySelector('#overview-custom .esp-dev[data-esp="' + id + '"]');
      if (!c) return null;
      return {cls: c.className, main: (c.querySelector('.reading.esp-v .v') || {}).textContent, modes: c.querySelectorAll('.esp-clim-mode').length,
              on: (c.querySelector('.esp-clim-mode.on') || {}).textContent, tgt: (c.querySelector('.esp-clim-tgt b') || {}).textContent,
              pow: (c.querySelector('.esp-clim-pow') || {}).textContent, fan: !!c.querySelector('.esp-clim-sub select')};
    }, cfg.ac);
    ok(ac && /esp-t-climate/.test(ac.cls) && ac.modes === 6 && ac.on === (vw[2] === 'desktop' ? 'Cool' : 'Heat') && /°C/.test(ac.tgt || '') && ac.pow === 'On' && ac.fan,
       W + 'the AC card: ' + JSON.stringify(ac));
    await shot('ac-card', '#overview-custom .esp-dev[data-esp="' + cfg.ac + '"]');
    if (vw[2] === 'desktop') {
      // − on the target: set:target=<one lower> sent
      const before = await p.evaluate(id => (STATE.status.esp.entities.filter(e => e.id === id)[0] || {}).values.target, cfg.ac);
      await p.click('#overview-custom .esp-dev[data-esp="' + cfg.ac + '"] .esp-clim-tgt button:first-child');
      let after = before;
      for (let i = 0; i < 40 && after === before; i++) { await wait(250); after = await p.evaluate(id => (STATE.status.esp.entities.filter(e => e.id === id)[0] || {}).values.target, cfg.ac); }
      ok(after === before - 1, W + 'the target one lower: ' + before + ' → ' + after);
      await p.click('#overview-custom .esp-dev[data-esp="' + cfg.ac + '"] .esp-clim-mode.m-heat');
      let mode = null;
      for (let i = 0; i < 40 && mode !== 'heat'; i++) { await wait(250); mode = await p.evaluate(id => (STATE.status.esp.entities.filter(e => e.id === id)[0] || {}).values.mode, cfg.ac); }
      ok(mode === 'heat', W + 'heat from the card: ' + mode);
      await wait(800);
      await shot('ac-card-heat', '#overview-custom .esp-dev[data-esp="' + cfg.ac + '"]');
    }
    const bl = await p.evaluate(id => {
      const c = document.querySelector('#overview-custom .esp-dev[data-esp="' + id + '"]');
      return c && {main: (c.querySelector('.reading.esp-v .v') || {}).textContent, small: Array.from(c.querySelectorAll('.reading.small .l')).map(x => x.textContent),
                   batt: (c.querySelector('.f-batt') || {}).textContent};
    }, cfg.living);
    ok(bl && /°C/.test(bl.main || '') && bl.small.indexOf('Humidity') >= 0 && /Battery 87/.test(bl.batt || ''), W + 'the BLE thermometer card: ' + JSON.stringify(bl));
    await shot('ble-sensor-card', '#overview-custom .esp-dev[data-esp="' + cfg.living + '"]');
    // its history
    await p.evaluate(id => { showTab('history'); setTimeout(() => pickHistoryDevice(id), 80); }, cfg.living);
    await wait(2500);
    await unstick();
    const hist = await p.evaluate(() => ({svg: document.querySelectorAll('#tab-history svg path, #tab-history canvas').length,
                                          text: (document.getElementById('tab-history') || {}).textContent || ''}));
    ok(hist.svg > 0 && /Temperature/.test(hist.text), W + 'the history of the thermometer: ' + hist.svg + ' ' + hist.text.slice(0, 120));
    await shot('ble-sensor-history', '#tab-history');
    // the AC in a rule's Do list
    if (vw[2] === 'desktop') {
      const opts = await p.evaluate(id => doOptionsFor(STATE.status, id, 'on').map(o => o[0]), cfg.ac);
      ok(opts.indexOf('set:mode=cool') >= 0 && opts.indexOf('set:') >= 0 && opts.indexOf('off') >= 0 && opts.indexOf('step:+1') >= 0,
         W + 'the AC\'s Do choices: ' + opts.join(', '));
    }
    ok(!errors.length, W + 'page errors: ' + errors.join(' | '));
    await ctx.close();
  }
  await b.close();
  console.log(JSON.stringify(out));
})().catch(e => { out.bad.push('the script: ' + String(e && e.stack || e).slice(0, 600)); console.log(JSON.stringify(out)); });
