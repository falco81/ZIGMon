// The page half of test/review5594_esp32_ui.py: the cards of an ESP32 gateway's things, at a
// desktop's width and a phone's. Prints one JSON line: {bad: [...], said: [...], checked: n}.
const { chromium } = require('playwright');
const cfg = JSON.parse(process.env.H_CFG);
const wait = ms => new Promise(r => setTimeout(r, ms));
const out = {bad: [], said: [], checked: 0};
const ok = (cond, what) => { out.checked++; if (!cond) out.bad.push(what); return cond; };
(async () => {
  const b = await chromium.launch();
  for (const vw of [[1440, 1800, 'desktop'], [390, 2600, 'phone']]) {
    const ctx = await b.newContext({viewport: {width: vw[0], height: vw[1]}, colorScheme: 'dark'});
    const p = await ctx.newPage();
    const errors = [];
    p.on('pageerror', e => errors.push(String(e).slice(0, 200)));
    p.setDefaultTimeout(15000);
    await p.goto(cfg.base + '/');
    await p.evaluate(async () => fetch('?api=login', {method: 'POST', credentials: 'same-origin',
      headers: {'Content-Type': 'application/json'}, body: JSON.stringify({name: 'owner', password: 'owner pass 12'})}));
    await p.goto(cfg.base + '/');
    await p.waitForFunction(() => window.STATE && STATE.status && (STATE.status.esp || {}).entities, null, {timeout: 15000});
    await p.evaluate(() => showTab('overview'));
    await wait(1500);
    const W = vw[2] + ': ';
    // ---- the Overview grid
    const card = async id => p.evaluate(id => {
      const c = document.querySelector('#overview-custom .esp-dev[data-esp="' + id + '"]');
      if (!c) return null;
      const q = s => c.querySelector(s);
      const t = s => (q(s) || {}).textContent || '';
      return {text: c.textContent, cls: c.className, tag: t('.dev-band .tag'), main: t('.reading.esp-v .v'),
              mainCls: (q('.reading.esp-v') || {}).className || '', mainL: t('.reading.esp-v .l'),
              last: t('.esp-last-r .v'), lastCls: (q('.esp-last-r') || {}).className || '',
              acts: Array.from(c.querySelectorAll('.esp-acts .btn')).map(x => x.className),
              refCorner: !!q('.readings.has-ref .esp-ref-corner.esp-act-refresh'),
              batt: t('.f-batt'), via: t('.f-via'), sig: t('.f-lqi'), mdl: t('.head .mdl'), sw: !!q('.esp-acts .sw'),
              setbox: !!q('.esp-setbox'), art: (q('.esp-dev-art') || {}).className || ''};
    }, id);
    const fr = await card(cfg.front);
    if (ok(fr, W + 'no card for the lock in the Overview grid')) {
      ok(fr.tag === 'online', W + 'the lock\'s pill: ' + fr.tag);
      ok(fr.mdl === 'ESP32 Gateway · Yeelock locks', W + 'the lock\'s model line: ' + fr.mdl);
      ok(fr.main === 'locked' && / ok/.test(fr.mainCls) && fr.mainL.toLowerCase() === 'lock', W + 'the lock\'s state: ' + JSON.stringify(fr));
      ok(/ok/.test(fr.art), W + 'the lock\'s icon not green: ' + fr.art);
      ok(/✓/.test(fr.last) && / ok/.test(fr.lastCls), W + 'the last action: ' + fr.last);
      ok(['open', 'unlock', 'lock'].every(a => fr.acts.some(c => c.indexOf('esp-act-' + a) >= 0)), W + 'the buttons: ' + fr.acts);
      ok(fr.refCorner && !fr.acts.some(c => /esp-act-refresh/.test(c)), W + 'the refresh by the lock\'s state (5.70.1), not on a line of its own: ' + fr.refCorner + ' ' + fr.acts);
      ok(fr.acts.filter(c => /esp-sensitive/.test(c)).length === 2, W + 'the sensitive ones: ' + fr.acts);
      ok(/^Battery \d+%$/.test(fr.batt.trim()), W + 'the battery: ' + fr.batt);
      ok(fr.via.trim() === 'via Hall', W + 'the way in: ' + fr.via);
      ok(/-58 dBm/.test(fr.sig), W + 'the gateway\'s Wi-Fi: ' + fr.sig);
    }
    const ga = await card(cfg.gar);
    if (ok(ga, W + 'no card for the garage box')) {
      ok(/\bcrit\b/.test(ga.cls) && ga.tag === 'crit', W + 'a low battery not said on the card: ' + ga.cls + ' ' + ga.tag);
    }
    // (5.78.1) a long failure stays inside its card (two lines at most)
    const longFail = await p.evaluate(id => {
      const c = document.querySelector('.esp-dev[data-esp="' + id + '"]');
      const v = c && c.querySelector('.esp-last-r.bad .v');
      if (!v) return {card: !!c, last: c ? (c.querySelector('.esp-last-r') || {}).className : null};
      const cr = c.getBoundingClientRect(), vr = v.getBoundingClientRect();
      return {inside: vr.right <= cr.right + 1 && vr.left >= cr.left - 1 && v.scrollWidth <= v.clientWidth + 1, h: vr.height, text: v.textContent.length};
    }, cfg.gar);
    ok(longFail && longFail.inside && longFail.h < 45 && longFail.text > 60, W + 'a long failure runs out of its card: ' + JSON.stringify(longFail));
    const fan = await card(cfg.fan);
    ok(fan && fan.sw && fan.main === 'off' && fan.mainL.toLowerCase() === 'switch', W + 'the switch: ' + JSON.stringify(fan));
    const lid = await card(cfg.lid);
    ok(lid && lid.main === 'yes' && !lid.acts.length, W + 'the binary sensor: ' + JSON.stringify(lid));
    const box = await card(cfg.box);
    ok(box && /21\.5/.test(box.main) && /°C/.test(box.text), W + 'the sensor: ' + JSON.stringify(box));
    const beam = await card(cfg.beam);
    ok(beam && beam.tag === 'gone' && beam.main === 'gone' && /esp-t-unknown/.test(beam.cls), W + 'the gone thing: ' + JSON.stringify(beam));
    ok(beam && beam.acts.some(c => /danger/.test(c)), W + 'the gone thing has no Remove: ' + JSON.stringify(beam && beam.acts));
    const gw = await p.evaluate(() => { const c = document.querySelector('#overview-custom .esp-gwtile'); return c ? c.textContent : null; });
    ok(gw && /ESP32 Gateway · ESP32-S3/.test(gw) && /online/.test(gw) && /v1\.0\.1/.test(gw) && /synced/.test(gw)
       && /Yeelock locks/.test(gw) && /Relay/.test(gw), W + 'the gateway\'s card: ' + gw);
    ok(await p.evaluate(() => document.getElementById('esp-dash').hidden), W + 'the locks drawn twice on the Overview');
    // ---- (firmware 1.0.1) the Status LED block on the gateway's card
    const ledOf = sel => p.evaluate(sel => {
      const c = document.querySelector(sel + ' .esp-led');
      if (!c) return null;
      return {seg: Array.from(c.querySelectorAll('.esp-seg button')).map(b => b.textContent + (b.classList.contains('on') ? '*' : '')),
              slider: (c.querySelector('input[type=range]') || {}).value, min: (c.querySelector('input[type=range]') || {}).min,
              max: (c.querySelector('input[type=range]') || {}).max, swatches: c.querySelectorAll('.esp-swatch').length,
              identify: !!c.querySelector('.esp-identify'), text: c.textContent,
              disabled: Array.from(c.querySelectorAll('button,input')).filter(x => x.disabled).length};
    }, sel);
    const L0 = await ledOf('#overview-custom .esp-gwtile');
    if (ok(L0, W + 'no Status LED block on the gateway\'s card')) {
      // the desktop pass sees what the Python half set (status, 90); the phone's what the desktop's clicks left
      const first = vw[2] === 'desktop';
      ok(L0.seg.join(',') === (first ? 'Off,Status*,Manual' : 'Off,Status,Manual*'), W + 'the mode, as the gateway reports it: ' + L0.seg);
      ok(L0.slider === (first ? '90' : '140') && L0.min === '1' && L0.max === '255', W + 'the brightness slider: ' + JSON.stringify(L0));
      ok(L0.swatches === (first ? 0 : 8), W + 'colours offered only while manual: ' + L0.swatches);
      ok(L0.identify && /GPIO 48/.test(L0.text) && L0.disabled === 0, W + 'Identify, the pin: ' + JSON.stringify(L0));
    }
    // LED entities drawn by their type alone: a switch, two choices, a number
    const ledKinds = await p.evaluate(gwid => ['status', 'mode', 'color', 'brightness'].map(k => {
      const c = document.querySelector('#overview-custom .esp-dev[data-esp="esp:' + gwid + ':led.' + k + '"]');
      return c ? [k, c.className, !!c.querySelector('.esp-setbox'), !!c.querySelector('.esp-acts .sw')] : [k, null];
    }), cfg.gwid);
    const LK = {}; ledKinds.forEach(k => { LK[k[0]] = k; });
    ok(LK.status[1] && LK.status[3], W + 'led.status as a switch: ' + JSON.stringify(LK.status));
    ok(LK.mode[1] && LK.mode[2] && LK.color[1] && LK.color[2], W + 'led.mode / led.color as choices: ' + JSON.stringify(ledKinds));
    ok(LK.brightness[1] && /esp-t-number/.test(LK.brightness[1]) && LK.brightness[2], W + 'led.brightness as a number: ' + JSON.stringify(LK.brightness));
    if (vw[2] === 'desktop') {
      // Manual: sent at once, the colours appear once the gateway says so
      await p.click('#overview-custom .esp-gwtile .esp-led .esp-seg button:has-text("Manual")');
      let L1 = null;
      for (let i = 0; i < 40; i++) { await wait(250); L1 = await ledOf('#overview-custom .esp-gwtile'); if (L1 && L1.swatches) break; }
      ok(L1 && L1.seg.join(',') === 'Off,Status,Manual*' && L1.swatches === 8, W + 'Manual, the colours: ' + JSON.stringify(L1));
      // a colour that the gateway refuses: put back, with the error
      let fail = true;
      await p.route(u => u.search.indexOf('api=esp-command') >= 0, route => {
        if (fail) { fail = false; return route.fulfill({status: 502, contentType: 'application/json', body: JSON.stringify({ok: false, error: 'the gateway said no'})}); }
        return route.continue();
      });
      await p.click('#overview-custom .esp-gwtile .esp-led .esp-seg button:has-text("Off")');
      await wait(700);
      const L2 = await ledOf('#overview-custom .esp-gwtile');
      ok(L2 && L2.seg.join(',') === 'Off,Status,Manual*', W + 'a failed change not put back: ' + JSON.stringify(L2 && L2.seg));
      const t = await p.evaluate(() => document.body.textContent);
      ok(/the gateway said no/.test(t), W + 'the error not said');
      await p.unroute(u => u.search.indexOf('api=esp-command') >= 0);
      // the brightness: the slider, sent once it rests
      await p.evaluate(() => {
        const s = document.querySelector('#overview-custom .esp-gwtile .esp-led input[type=range]');
        [100, 120, 140].forEach(v => { s.value = v; s.dispatchEvent(new Event('input')); });
      });
      let L3 = null;
      for (let i = 0; i < 40; i++) { await wait(250); L3 = await p.evaluate(gwid => {
        const e = ((STATE.status.esp || {}).entities || []).filter(x => x.id === 'esp:' + gwid + ':led.brightness')[0];
        return e ? e.value : null; }, cfg.gwid); if (L3 === 140) break; }
      ok(L3 === 140, W + 'the brightness from the slider: ' + L3);
      // Identify from the card
      await p.click('#overview-custom .esp-gwtile .esp-led .esp-identify');
      await wait(1200);
      const t2 = await p.evaluate(() => document.body.textContent);
      ok(/blinks its LEDs for 120 s/.test(t2) && await p.evaluate(() => !!document.querySelector('#overview-custom .esp-gwtile .esp-led .esp-identify.on')), W + 'Identify not said, or not shown on');
    }
    // an unknown type in a card: a number and a choice by their type
    const kinds = await p.evaluate(() => {
      const st = JSON.parse(JSON.stringify(STATE.status));
      const e0 = st.esp.entities.filter(e => e.type === 'lock')[0];
      const mk = (type, extra) => Object.assign({}, e0, {id: e0.id + type, type: type, actions: [], confirm: [], attrs: [],
                                                         values: {}, last: null}, extra);
      st.esp.entities.push(mk('number', {actions: ['set'], value: 40, unit: '%', min: 0, max: 100}),
                           mk('select', {actions: ['set'], value: 'quiet', options: ['auto', 'quiet', 'boost']}),
                           mk('button', {actions: ['press']}), mk('cover', {actions: ['open', 'close', 'stop'], value: 'open'}),
                           mk('text', {value: 'hello'}));
      const d0 = st.devices.filter(d => d.id === e0.id)[0];
      return ['number', 'select', 'button', 'cover', 'text'].map(t => {
        const c = buildDeviceCard(Object.assign({}, d0, {id: e0.id + t}), st);
        return [t, c.className, (c.querySelector('.reading.esp-v .v') || {}).textContent || '', !!c.querySelector('.esp-setbox'),
                Array.from(c.querySelectorAll('.esp-acts .btn')).map(x => x.textContent.trim()).join(',')];
      });
    });
    const K = {}; kinds.forEach(k => { K[k[0]] = k; });
    ok(/esp-t-number/.test(K.number[1]) && K.number[2] === '40%' && K.number[3], W + 'a number: ' + K.number);
    ok(K.select[2] === 'quiet' && K.select[3], W + 'a select: ' + K.select);
    ok(/Press/.test(K.button[4]), W + 'a button: ' + K.button);
    ok(K.cover[2] === 'open' && /Close/.test(K.cover[4]) && /Stop/.test(K.cover[4]), W + 'a cover: ' + K.cover);
    ok(K.text[2] === 'hello' && !K.text[4], W + 'a text: ' + K.text);
    // the confirm step: Unlock asks, "No" sends nothing
    if (vw[2] === 'desktop') {
      await p.click('#overview-custom .esp-dev[data-esp="' + cfg.front + '"] .esp-act-unlock');
      await wait(400);
      const modal = await p.evaluate(() => { const m = document.getElementById('zmodal'); return m && !m.hidden ? m.textContent : ''; });
      ok(/Unlock Front drawer/.test(modal), W + 'no confirm step for unlock: ' + modal.slice(0, 120));
      await p.click('#zmodal-foot button >> nth=0');
      await wait(1500);
      ok((await card(cfg.front)).main === 'locked', W + 'unlocked after "No"');
      // lock: no confirm, the spinner while it works, then the new last action
      await p.click('#overview-custom .esp-dev[data-esp="' + cfg.front + '"] .esp-act-lock');
      let spun = false;
      for (let i = 0; i < 30 && !spun; i++) {
        spun = await p.evaluate(id => !!document.querySelector('#overview-custom .esp-dev[data-esp="' + id + '"] .esp-wait, '
          + '#overview-custom .esp-dev[data-esp="' + id + '"] .btn.busy'), cfg.front);
        await wait(50);
      }
      ok(spun, W + 'no spinner while it worked');
      await wait(2500);
      const after = await card(cfg.front);
      ok(/locked ✓/.test(after.last), W + 'the last action after Lock: ' + after.last);
      // the object view
      await p.evaluate(id => openObject('device:' + id), cfg.front);
      await wait(1200);
      const pop = await p.evaluate(() => { const x = document.querySelector('.objpop, #objpop, .obj-pop'); return x ? x.textContent : document.body.textContent; });
      ok(['gateway', 'module', 'last_action', 'last_ok', 'available', 'unlock', 'refresh'].every(k => pop.indexOf(k) >= 0),
         W + 'the object view lacks a member');
      await p.keyboard.press('Escape');
      // the Overview picker: a thing taken off the grid is offered under its gateway, and its card is on the locks card
      await p.evaluate(id => { saveOverviewLayout(overviewLayoutIds(STATE.status).filter(x => x !== id)); }, cfg.front);
      await wait(2500);
      const pick = await p.evaluate(id => {
        const o = Array.from(document.querySelectorAll('#ov-add-select option')).filter(x => x.value === id)[0];
        // a long list is grouped by heading: the lock's is its gateway's
        return o ? [o.textContent, optionGroup(id, o.textContent), optionGroup(id.split(':').slice(0, 2).join(':'), '')] : null;
      }, cfg.front);
      ok(pick && /Front drawer/.test(pick[0]) && pick[0].indexOf('🔒') === 0 && pick[1] === 'ESP32 gateway Hall'
         && pick[2] === 'ESP32 gateway Hall', W + 'the picker for the lock: ' + JSON.stringify(pick));
      // (5.59.6) and no "Locks and gateway controls" strip draws it instead: it is back through Add to Overview
      ok(await p.evaluate(() => document.getElementById('esp-dash').hidden && !document.querySelector('#esp-dash .esp-tile')),
         W + 'the locks strip is still drawn on the Overview');
      await p.evaluate(id => { saveOverviewLayout(overviewLayoutIds(STATE.status).concat([id])); }, cfg.front);
      await wait(2000);
    }
    if (vw[2] === 'phone') {
      const over = await p.evaluate(() => document.documentElement.scrollWidth - window.innerWidth);
      ok(over <= 0, W + 'the page is wider than the phone by ' + over);
    }
    // ---- the Devices tab: the things under their gateway
    await p.evaluate(() => showTab('devices'));
    await wait(1200);
    const rows = await p.evaluate(() => Array.from(document.querySelectorAll('#devices-table tbody tr')).map(tr =>
      [tr.className, (tr.querySelector('td b') || {}).textContent]));
    const at = rows.findIndex(r => r[1] === 'Hall');
    ok(at >= 0 && rows.slice(at + 1, at + 8).every(r => /esp-kid/.test(r[0])), W + 'the Devices tab not grouped: ' + JSON.stringify(rows));
    // ---- Settings - Devices: the gateway, its modules, their things
    await p.evaluate(() => { showTab('control'); showControlSection('dev-devices'); });
    await wait(2500);
    // (5.62.1) the gateway is a tile; its modules and their things are in its sheet, one module opened at a time
    const tree = await p.evaluate(() => {
      const t = document.querySelector('#esp-card .esp-gwt');
      if (!t) return null;
      t.click();
      const box = document.querySelector('#esp-sheet .esp-sh-box');
      if (!box) return null;
      const mods = [], tools = [];
      let sw = 0;
      Array.from(box.querySelectorAll('.esp-mtile')).map(x => x.dataset.module).forEach(id => {
        ESP.sheet.mod = id; ESP.sheet.all[id] = true; ESP.sheet.kept[id] = true; espSheetDraw();
        const pn = box.querySelector('.esp-mpanel');
        mods.push([pn.querySelector('.esp-mpanel-tl b').textContent, pn.querySelectorAll('.esp-ent').length, pn.querySelectorAll('.esp-ent.gone').length]);
        sw += pn.querySelectorAll('.esp-ent .sw').length;
        pn.querySelectorAll('.esp-ent-tools .btn').forEach(x => tools.push(x.textContent.trim()));
      });
      ESP.sheet.mod = null; espSheetDraw(); espSheetSec('overview');
      return {mods, switches: sw, tests: tools, fold: !t.querySelector('.esp-ent, .esp-mod-sec')};
    });
    const LS = await ledOf('#esp-sheet .esp-sh-box');
    if (process.env.H_SHOT) {            // H_SHOT=<dir>: pictures of the LED block, to look at
      const sh = async (sel, name) => { const e = await p.$(sel); if (e) await e.screenshot({path: process.env.H_SHOT + '/' + vw[2] + '-' + name + '.png'}); };
      await sh('#esp-sheet .esp-led', 'settings-led');
      await p.evaluate(() => showTab('overview'));
      await wait(1200);
      await sh('#overview-custom .esp-gwtile', 'overview-gateway');
      await sh('#overview-custom .esp-dev[data-esp="esp:' + cfg.gwid + ':led.brightness"]', 'led-brightness');
      await sh('#overview-custom .esp-dev[data-esp="esp:' + cfg.gwid + ':led.mode"]', 'led-mode');
      await p.evaluate(() => { showTab('control'); showControlSection('dev-devices'); });
      await wait(1500);
    }
    await p.evaluate(() => espSheetClose());
    ok(LS && LS.seg.length === 3 && LS.identify && LS.slider, W + 'no Status LED block in Settings: ' + JSON.stringify(LS));
    if (ok(tree, W + 'no gateway in Settings')) {
      const M = {}; tree.mods.forEach(m => { M[m[0]] = m; });
      ok(M['Yeelock locks'] && M['Yeelock locks'][1] === 3 && M['Relay'] && M['Relay'][1] === 2
         && M['Climate'] && M['Climate'][2] === 1, W + 'the modules and their things: ' + JSON.stringify(tree.mods));
      ok(tree.switches >= 6 && tree.tests.filter(x => x === 'Test').length === 3 && tree.tests.indexOf('Remove') >= 0 && tree.fold,
         W + 'the rows\' tools: ' + JSON.stringify(tree));
    }
    // ---- Find anything
    await p.evaluate(() => openFind());
    await p.keyboard.type('Front dr');
    await wait(700);
    const found = await p.evaluate(() => document.getElementById('findlist').textContent);
    ok(/Front drawer/.test(found), W + 'Find anything does not find the lock: ' + found.slice(0, 200));
    await p.keyboard.press('Escape');
    // ---- no secret on the page
    const html = await p.content();
    ok(cfg.key && html.indexOf(cfg.key) < 0, W + 'the device key on the page');
    ok(errors.length === 0, W + 'page errors: ' + errors.join(' | '));
    out.said.push(W + 'checked');
    // ---- (5.82.1) Detect: one tick for a whole module, all / none / some (a dash)
    {
      let r = await p.evaluate(async () => {
        const real = window.espAsk;
        window.espAsk = () => Promise.resolve({modules: [
          {id: 'tuyalock', name: 'Tuya locks', version: '1.1.0', entities: [
            {id: 'tuya_a', name: 'A', type: 'lock', actions: ['open']}, {id: 'tuya_b', name: 'B', type: 'lock', actions: ['open']}]},
          {id: 'led', name: 'Status LED', version: '1.0.0', entities: [{id: 'led_x', name: 'X', type: 'switch', actions: ['on', 'off']}]},
          {id: 'proxy', name: 'Bluetooth proxy', version: '1.0.0', entities: []}],
          use: {led_x: false}, pending: ['led_x']});
        espDetect({id: 'gw-test', name: 'GW'}, false);
        const wt = (f) => new Promise((res) => { const t0 = Date.now(); (function q() { if (f() || Date.now() - t0 > 5000) res(); else setTimeout(q, 50); })(); });
        await wt(() => document.querySelectorAll('#zmodal .esp-mod-all').length === 2);
        const mods = () => Array.from(document.querySelectorAll('#zmodal .esp-mod-pick')).map((m) => {
          const a = m.querySelector('.esp-mod-all');
          return {all: a ? (a.indeterminate ? 'some' : a.checked ? 'all' : 'none') : null,
            ents: Array.from(m.querySelectorAll('.esp-ent input')).map((x) => x.checked),
            cnt: (m.querySelector('.esp-mod-cnt') || {}).textContent || ''};
        });
        const st = [mods()];
        // (5.82.3) what came after the choice: tagged new, unticked
        const news = Array.from(document.querySelectorAll('#zmodal .esp-ent .esp-tag.new')).map((x) => x.closest('.esp-ent').querySelector('b').textContent);
        const badge = espGwBadges({enabled: true, online: true, key_set: true, new_n: 2, modules: []}).map((b) => b[1]);
        const tuya = document.querySelectorAll('#zmodal .esp-mod-all')[0];
        tuya.click(); st.push(mods());                                   // all -> none
        document.querySelector('#zmodal .esp-mod-pick .esp-ent input').click(); st.push(mods());   // one back: some
        tuya.click(); st.push(mods());                                   // some -> all
        document.querySelectorAll('#zmodal .esp-mod-all')[1].click(); st.push(mods());   // the LED module on
        window.espAsk = real;
        closeZModal();
        st.news = news; st.badge = badge;
        return {st: st, news: news, badge: badge};
      });
      ok(r.news.join() === 'X', W + 'Detect: a thing new since the choice is tagged new: ' + JSON.stringify(r.news));
      ok(r.badge.join() === '2 new \u2013 choose in Detect', W + 'the card says how many wait for Detect: ' + JSON.stringify(r.badge));
      r = r.st;
      const j = JSON.stringify(r);
      ok(r[0][0].all === 'all' && r[0][0].cnt === '2 of 2' && r[0][1].all === 'none' && r[0][1].cnt === '0 of 1' && r[0][2].all === null,
        W + 'Detect: each module with things has its own tick and count: ' + j);
      ok(r[1][0].all === 'none' && r[1][0].ents.join() === 'false,false'
        && r[2][0].all === 'some' && r[2][0].cnt === '1 of 2'
        && r[3][0].all === 'all' && r[3][0].ents.join() === 'true,true'
        && r[4][1].all === 'all' && r[4][1].ents.join() === 'true', W + 'Detect: the module tick sets all, the dash shows some: ' + j);
    }
    await ctx.close();
  }
  await b.close();
  console.log(JSON.stringify(out));
})().catch(e => { out.bad.push('the script: ' + String(e).slice(0, 300)); console.log(JSON.stringify(out)); process.exit(0); });
