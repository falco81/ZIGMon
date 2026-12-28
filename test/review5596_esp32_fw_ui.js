// The page half of test/review5596_esp32_fw.py: the Firmware section of the ESP32 gateways card, the
// upload's preview, the Update dialog and its live progress, a gateway's firmware row and badge, the
// Configuration dialog drawn from GET /config (an error under its field, the safe apply's countdown),
// the actions, the web password shown once, the templates - at a desktop's width and a phone's, with a
// screenshot of each into cfg.shots. Prints one JSON line: {bad: [...], said: [...], checked: n}.
const { chromium } = require('playwright');
const fs = require('fs');
const cfg = JSON.parse(process.env.H_CFG);
const wait = ms => new Promise(r => setTimeout(r, ms));
const out = {bad: [], said: [], checked: 0};
const ok = (cond, what) => { out.checked++; if (!cond) out.bad.push(what); return cond; };
fs.mkdirSync(cfg.shots, {recursive: true});
(async () => {
  const b = await chromium.launch();
  for (const vw of [[1440, 1300, 'desktop'], [390, 1100, 'phone']]) {
    const ctx = await b.newContext({viewport: {width: vw[0], height: vw[1]}, colorScheme: 'dark', acceptDownloads: true});
    const p = await ctx.newPage();
    const errors = [];
    p.on('pageerror', e => errors.push(String(e).slice(0, 300)));
    p.setDefaultTimeout(20000);
    const W = vw[2] + ': ';
    const shot = async (name, sel) => {
      const path = cfg.shots + '/' + vw[2] + '-' + name + '.png';
      try {
        if (sel) { const e = await p.$(sel); if (e) { await e.screenshot({path}); return; } }
        await p.screenshot({path});
      } catch (e) { out.said.push('shot ' + name + ': ' + String(e).slice(0, 120)); }
    };
    const modalShot = name => shot(name, '#zmodal-box');
    await p.goto(cfg.base + '/');
    await p.evaluate(async () => fetch('?api=login', {method: 'POST', credentials: 'same-origin',
      headers: {'Content-Type': 'application/json'}, body: JSON.stringify({name: 'owner', password: 'owner pass 12'})}));
    await p.goto(cfg.base + '/');
    await p.waitForFunction(() => window.STATE && STATE.status && (STATE.status.esp || {}).gateways, null, {timeout: 20000});
    await p.evaluate(() => { showTab('control'); showControlSection('dev-devices'); });
    await p.waitForSelector('#esp-fw-host .espfw', {timeout: 20000});
    // the bars that stay at the top of the window would cover the top of an element's screenshot
    await p.evaluate(() => Array.from(document.querySelectorAll('body *')).forEach(x => { const c = getComputedStyle(x).position; if ((c === 'sticky' || c === 'fixed') && !x.closest('#zmodal') && x.id !== 'toast') x.style.position = 'static'; }));
    await wait(600);
    // ---- the Firmware section and the gateway's card
    const sec = await p.evaluate(() => {
      const s = document.querySelector('#esp-fw-host .espfw');
      const rows = Array.from(s.querySelectorAll('.espfw-tr:not(.espfw-th)'));
      // (5.62.1) the gateway's tile says the update; its firmware row and Configure are in its sheet
      const hall = document.querySelector('#esp-host .esp-gwt');
      const badge = hall && (hall.querySelector('.esp-gwt-st .esp-gwt-sl.info .esp-gwt-sw') || {}).textContent;
      if (hall) espGwOpen(hall.dataset.gw, 'firmware');
      const sh = document.querySelector('#esp-sheet .esp-sh-box');
      const res = {rows: rows.map(r => r.querySelector('.espfw-v b').textContent + ' ' + r.querySelector('.espfw-chip').textContent),
              on: rows.map(r => r.querySelector('.espfw-on').textContent), head: s.querySelector('.espfw-ht span').textContent,
              badge: badge,
              fwrow: sh && (sh.querySelector('.espfw-row') || {}).textContent,
              cfgBtn: !!(sh && sh.querySelector('.esp-cfg-btn'))};
      return res;
    });
    ok(sec.rows.indexOf('1.0.8 esp32s3') >= 0 && sec.rows.indexOf('1.0.4 esp32c3') >= 0, W + 'the repository rows: ' + sec.rows);
    ok(/install requests ignored/.test(sec.head) && /automatic updates off/.test(sec.head), W + 'the head: ' + sec.head);
    if (vw[2] === 'desktop') {         // (the phone sees Hall after the desktop updated it)
      ok(sec.badge === 'Update 1.0.8', W + 'the badge on the gateway: ' + sec.badge);
      ok(/Firmware 1\.0\.7/.test(sec.fwrow || '') && /Update available · 1\.0\.8/.test(sec.fwrow || ''), W + 'the firmware row: ' + sec.fwrow);
    } else ok(!sec.badge && /Firmware 1\.0\.9/.test(sec.fwrow || ''), W + 'after the update: ' + sec.badge + ' ' + sec.fwrow);
    ok(sec.cfgBtn, W + 'no Configure button');
    // the gateway's sheet on its Firmware section
    try { await (await p.$('#esp-sheet .esp-sh-box')).screenshot({path: cfg.shots + '/' + vw[2] + '-gateway-card.png'}); } catch (e) { out.said.push('gateway-card: ' + String(e).slice(0, 120)); }
    await p.evaluate(() => espSheetClose());
    await shot('firmware-section', '#esp-fw-host .espfw');
    // the overview's gateway card and the devices table carry the badge too
    const badges = await p.evaluate(gw => {
      const st = STATE.status; const g = (st.esp.gateways || []).filter(x => x.id === gw)[0];
      return {fw_update: g && g.fw_update};
    }, cfg.hall);
    if (vw[2] === 'desktop') ok(badges.fw_update === '1.0.8', W + 'the status badge: ' + JSON.stringify(badges));
    // ---- the upload: a bad file, then a good one, with its preview
    const pick = async path => {
      const inp = await p.$('#esp-fw-host .espfw-drop input[type=file]');
      await inp.setInputFiles(path);
      await p.waitForSelector('#esp-fw-host .espfw-prev', {timeout: 8000});
      await wait(300);
    };
    await pick(cfg.bad);
    const badp = await p.evaluate(() => document.querySelector('.espfw-prev').className + ' | ' + document.querySelector('.espfw-prev').textContent);
    ok(/bad/.test(badp) && /magic 0xE9/.test(badp), W + 'the bad file preview: ' + badp);
    await shot('upload-refused', '#esp-fw-host .espfw-prev');
    await p.click('.espfw-prev-acts .btn');
    await pick(cfg.bin);
    const goodp = await p.evaluate(() => document.querySelector('.espfw-prev').textContent);
    ok(/1\.0\.9/.test(goodp) && /esp32s3/.test(goodp) && /SHA-256/.test(goodp), W + 'the preview: ' + goodp);
    await p.fill('.espfw-notes-in', 'From the page: the preview works');
    await shot('upload-preview', '#esp-fw-host .espfw-prev');
    if (vw[2] === 'desktop') {
      await p.click('.espfw-prev-acts .btn.primary');
      const up = await p.waitForFunction(() => (ESP.d.firmware.repo || []).some(f => f.version === '1.0.9'), null, {timeout: 15000}).then(() => true, () => false);
      ok(up, W + 'the upload from the page');
      await wait(500);
    } else {
      await p.click('.espfw-prev-acts .btn');
    }
    // (5.86) the tile says the whole hardware model on a line of its own
    const model = await p.evaluate(() => Array.from(document.querySelectorAll('#esp-host .esp-gwt .esp-gwt-model')).map(e => e.textContent));
    ok(model.length >= 2 && model.every(m => /ESP32/.test(m)) && model.indexOf('ESP32-S3 (generic board)') >= 0, W + 'the models on the tiles: ' + model);
    // (5.89.1) design B: a line per thing; (5.90.1) a tile as tall as its lines, the tiles of one row as tall as its tallest
    const foot = await p.evaluate(() => {
      const base = {enabled: true, online: true, key_set: true, address: '10.0.0.9', modules: [], hello: {net: 'eth'}};
      const mk = extra => { const t = espGwTile(Object.assign({id: 'x' + Math.random(), name: 'Test'}, base, extra)); t.style.width = '380px'; return t; };
      const box = document.createElement('div'); box.style.cssText = 'position:absolute;left:0;top:0;display:flex;gap:10px;align-items:flex-start';
      const none = mk({fw: {}});
      const two = mk({fw: {job: {state: 'sending', progress: 38, done: false, kind: 'firmware'}}, radio_fw: {job: {state: 'sending', progress: 12, done: false}}});
      const four = mk({fw: {update: '1.11.3', api: true}, radio_fw: {update: '1.1.4'}, new_n: 2, key_set: false});
      // the most a tile can say at once: seven lines
      const most = mk({fw: {job: {state: 'sending', progress: 40, done: false, kind: 'firmware'}}, radio_fw: {job: {state: 'sending', progress: 5, done: false}},
        radio2: {state: 'no_answer'}, key_set: false, req_pending: {words: 'radio 1.1.4', kind: 'radio'}, modules: [{id: 'ir', restarting: true}], new_n: 3});
      const unknown = mk({fw: {job: {state: 'sending', done: false, kind: 'firmware'}}});
      [none, two, four, unknown, most].forEach(t => box.appendChild(t)); document.body.appendChild(box);
      const lines = t => Array.from(t.querySelectorAll('.esp-gwt-sl')).map(l => l.className.replace('esp-gwt-sl ', '') + ':' + l.querySelector('.esp-gwt-sw').textContent
        + (l.querySelector('.esp-gwt-sp') ? '|' + l.querySelector('.esp-gwt-sp').textContent : '') + (l.querySelector('.esp-gwt-sbtn') ? '|' + l.querySelector('.esp-gwt-sbtn').textContent : ''));
      const r = {h: [none, two, four, unknown, most].map(t => Math.round(t.getBoundingClientRect().height)),
        sh: [none, two, four, unknown, most].map(t => Math.round(t.querySelector('.esp-gwt-st').getBoundingClientRect().height)),
        none: lines(none), two: lines(two), four: lines(four), unknown: lines(unknown), most: lines(most),
        cut: [none, two, four, unknown, most].some(t => Array.from(t.querySelectorAll('.esp-gwt-sw')).some(w => w.scrollWidth > w.clientWidth + 1 || getComputedStyle(w).textOverflow === 'ellipsis')),
        fill: (two.querySelector('.esp-gwt-sb i') || {style: {}}).style.width,
        over: [none, two, four, most].some(t => { const a = t.querySelector('.esp-gwt-st').getBoundingClientRect(), b = t.querySelector('.esp-gwt-f').getBoundingClientRect(); return a.bottom > b.top + 0.5; })};
      // the Open/Update button opens its section and not just the sheet
      const btn = four.querySelector('.esp-gwt-sbtn'); r.btnTitle = btn && btn.title;
      // the same five in the page's tile grid, one row: each as tall as the tallest
      const grid = document.createElement('div'); grid.className = 'esp-gwgrid tiles';
      grid.style.cssText = 'position:absolute;left:0;top:900px;width:1960px;grid-template-columns:repeat(5,380px)';
      const again = [{fw: {}}, {fw: {update: '1.11.3', api: true}, radio_fw: {update: '1.1.4'}, new_n: 2, key_set: false}].map(mk)
        .concat([mk({fw: {}}), mk({fw: {}})]);
      again.forEach(t => { t.style.width = ''; grid.appendChild(t); }); document.body.appendChild(grid);
      r.gridH = again.map(t => Math.round(t.getBoundingClientRect().height));
      r.gridFoot = again.map(t => Math.round(t.querySelector('.esp-gwt-f').getBoundingClientRect().bottom - t.getBoundingClientRect().bottom));
      grid.remove();
      box.id = 'gwt-foot-test'; box.style.background = '#0d1117'; box.style.padding = '12px'; box.style.zIndex = 99999;
      return r;
    });
    ok(foot.h[0] < foot.h[2] && foot.h[2] < foot.h[4] && foot.sh[0] < foot.sh[4], W + 'a tile is not as tall as its lines: ' + foot.h + ' / ' + foot.sh);
    ok(foot.gridH.every(h => h === foot.gridH[0]) && foot.gridFoot.every(d => d === foot.gridFoot[0]),
      W + 'the tiles of one row not as tall as the tallest, or their foot not at the bottom: ' + foot.gridH + ' / ' + foot.gridFoot);
    ok(foot.none.length === 1 && /^fine:All good/.test(foot.none[0]), W + 'nothing to say: ' + foot.none);
    ok(foot.two.length === 2 && foot.two[0] === 'busy:Updating|38 %' && foot.two[1] === 'busy:Radio updating|12 %' && foot.fill === '38%', W + 'two jobs, a bar each: ' + foot.two + ' ' + foot.fill);
    ok(foot.four.length === 4 && /^warn:No key\|Open$/.test(foot.four[0]) && foot.four[1] === 'info:Update 1.11.3|Update\u2026'
       && foot.four[2] === 'info:Radio 1.1.4|Update\u2026' && /^info:3 new|^info:2 new/.test(foot.four[3]) && !foot.four.some(l => /more/.test(l)), W + 'four things, every one: ' + foot.four);
    ok(foot.most.length === 7 && !foot.cut, W + 'the most a tile can say, all of it, none cut: ' + foot.most + ' cut=' + foot.cut);
    ok(foot.unknown.length === 1 && foot.unknown[0] === 'busy:Updating|', W + 'a job without a per cent: ' + foot.unknown);
    ok(!foot.over, W + 'the status block runs into the buttons');
    ok(/section/.test(foot.btnTitle || ''), W + 'the button: ' + foot.btnTitle);
    try { await (await p.$('#gwt-foot-test')).screenshot({path: cfg.shots + '/' + vw[2] + '-tile-status.png'}); } catch (e) { out.said.push('tile-status: ' + String(e).slice(0, 120)); }
    await p.evaluate(() => document.getElementById('gwt-foot-test').remove());
    // (5.86) Update all: each gateway its own hardware's newest, shown before it starts
    await p.evaluate(() => Array.from(document.querySelectorAll('#esp-fw-host .espfw-h .btn')).find(b => /Update all/.test(b.textContent)).click());
    await p.waitForSelector('#zmodal .espfw-pick .espfw-gw');
    const all = await p.evaluate(() => Array.from(document.querySelectorAll('#zmodal .espfw-gw')).map(r => r.className + ' ' + r.textContent));
    if (vw[2] === 'desktop') ok(all.some(r => / on/.test(r) && /Hall/.test(r) && /1\.0\.7 → 1\.0\.9/.test(r)), W + 'Hall in Update all: ' + all.join(' | '));
    ok(all.some(r => /Attic/.test(r) && / off/.test(r) && /remotely/.test(r)), W + 'the attic left out, said why: ' + all.join(' | '));
    // (5.86.1) one gateway to update: no All at once switch
    ok(await p.evaluate(() => !document.querySelector('#espfw-all-at-once')), W + 'All at once offered for one gateway');
    await modalShot('update-all-dialog');
    await p.evaluate(() => Array.from(document.querySelectorAll('#zmodal button')).find(b => /Cancel/.test(b.textContent)).click());
    await wait(300);
    // (5.86.1) two to update: All at once, off; on, the dialog says so and the daemon is asked so
    await p.evaluate(() => {
      window.__realPost = post; window.__sent = [];
      post = function (what, body) {
        if (what === 'esp-admin' && body && body.action === 'fw_update_all_plan')
          return Promise.resolve({count: 2, plan: [{id: 'a', name: 'One', board: '', from: '1.0.1', to: '1.0.2', fw: 'x'},
                                                   {id: 'b', name: 'Two', board: '', from: '1.0.1', to: '1.0.2', fw: 'x'}]});
        if (what === 'esp-admin' && body && body.action === 'fw_update_all') { window.__sent.push(body); return Promise.resolve({message: 'queued', batches: []}); }
        return window.__realPost.apply(this, arguments);
      };
      espFwUpdateAllDialog(false);
    });
    await p.waitForSelector('#espfw-all-at-once');
    const sw0 = await p.evaluate(() => document.querySelector('#espfw-all-at-once input').checked);
    ok(sw0 === false, W + 'the All at once switch, off by default: ' + sw0);
    ok(/one at a time/.test(await p.evaluate(() => document.querySelector('#zmodal .espfw-seq').textContent)), W + 'two: one at a time by default');
    await p.evaluate(() => { const s = document.querySelector('#espfw-all-at-once input'); s.checked = true; s.dispatchEvent(new Event('change')); });
    ok(/all at once/.test(await p.evaluate(() => document.querySelector('#zmodal .espfw-seq').textContent)), W + 'the dialog does not say all at once');
    await modalShot('update-all-at-once');
    await p.evaluate(() => Array.from(document.querySelectorAll('#zmodal-foot button')).find(b => /Update all/.test(b.textContent)).click());
    await wait(400);
    await p.evaluate(() => { const b = Array.from(document.querySelectorAll('#zmodal button, .zconfirm button')).find(x => /^Update 2/.test(x.textContent.trim())); if (b) b.click(); });
    await p.waitForFunction(() => window.__sent.length > 0, null, {timeout: 5000}).catch(() => {});
    const sent = await p.evaluate(() => { post = window.__realPost; return window.__sent; });
    ok(sent.length === 1 && sent[0].parallel === true, W + 'all at once asked of the daemon: ' + JSON.stringify(sent));
    await p.evaluate(() => { if (typeof closeZModal === 'function') closeZModal(); });
    await wait(300);
    // (5.88) Update all made three batches (one per chip and board): the progress dialog shows every one, not the first
    const dl = await p.evaluate(async () => {
      const it = (n) => ({id: n, name: n, from: '1.0.1', to: '1.0.2', state: 'sending', done: false, sent: 1000, size: 10000});
      const mk = (id, chip) => ({id: id, kind: 'update', version: '1.0.2', chip: chip, by: 'pin', done: false, items: [it('GW-' + id)]});
      ESP.d.firmware.batches = [mk('b1', 'esp32s3'), mk('b2', 'esp32c5'), mk('b3', 'esp32s3')];
      window.__realApi = api;
      api = function (w) { return w === 'esp-admin' ? new Promise(function () {}) : window.__realApi.apply(this, arguments); };
      espFwProgressDialog(['b1', 'b2', 'b3']);
      await new Promise((r) => setTimeout(r, 300));
      const out = {boxes: document.querySelectorAll('#zmodal-body .espfw-batch, #zmodal-body .espfw-dlg > *').length,
                   text: document.querySelector('#zmodal-body').textContent, wide: document.querySelector('#zmodal-box').className};
      api = window.__realApi;
      return out;
    });
    ok(/GW-b1/.test(dl.text) && /GW-b2/.test(dl.text) && /GW-b3/.test(dl.text), W + 'Update all dialog shows every batch: ' + dl.text.slice(0, 300));
    ok(/large/.test(dl.wide), W + 'several batches get the large dialog: ' + dl.wide);
    await modalShot('update-all-progress');
    await p.evaluate(() => { if (typeof closeZModal === 'function') closeZModal(); });
    await wait(300);
    // (5.94.1) the Zero's row offers its whole SD card image (from GitHub, its SHA-256 said), the Pico's its UF2
    const extra = await p.evaluate(async () => {
      const keep = ESP.d.firmware.repo, real = window.post, asked = [];
      const fake = (chip, board, id) => ({id: id, version: '9.9.9', chip: chip, board: board, size: 1000, sha256: 'ab'.repeat(32),
                                          origin: 'github', running_on: [], notes: ''});
      ESP.d.firmware.repo = keep.concat([fake('linux', 'rpi-zero2w', 'zz1'), fake('rp2350', 'rpi-pico2w', 'zz2')]);
      drawEspFw();
      const rowOf = (id) => Array.from(document.querySelectorAll('#esp-fw-host .espfw-tr')).find((r) => (r.querySelector('.espfw-dl') || {}).href
                                                                                                   && r.querySelector('.espfw-dl').href.indexOf('id=' + id) > 0);
      const zr = rowOf('zz1'), pr = rowOf('zz2');
      const res = {zsd: !!(zr && zr.querySelector('.espfw-sdimg')), zuf: !!(zr && zr.querySelector('.espfw-uf2')),
                   psd: !!(pr && pr.querySelector('.espfw-sdimg')), puf: !!(pr && pr.querySelector('.espfw-uf2')),
                   other: document.querySelectorAll('#esp-fw-host .espfw-sdimg').length};
      const keepPi = ESP.d.firmware.pi_image;
      window.post = (w, body) => { asked.push(body); return Promise.resolve({ok: true, message: 'fetching'}); };
      const realClick = HTMLAnchorElement.prototype.click; let went = '';
      HTMLAnchorElement.prototype.click = function () { went = this.href; };
      const btn = () => rowOf('zz1').querySelector('.espfw-sdimg');
      // (5.94.2) none kept: Fetch SD image asks ZIGMon to fetch it
      ESP.d.firmware.pi_image = {kept: null, fetching: null, error: ''}; drawEspFw();
      res.none = btn().textContent; btn().click();
      await new Promise((r) => setTimeout(r, 200));
      // being fetched: how far, not pressable
      ESP.d.firmware.pi_image = {kept: null, fetching: {version: '9.9.9', size: 1000, got: 450}}; drawEspFw();
      res.fetching = btn().textContent + (btn().disabled ? ' disabled' : '');
      // kept: downloaded from ZIGMon, its SHA-256 said
      ESP.d.firmware.pi_image = {kept: {name: 'zigmon-gw-pi-9.9.9.img.gz', version: '9.9.9', size: 5 << 20, sha256: 'cd'.repeat(32), release: 'v9', at: 1}};
      drawEspFw();
      res.kept = btn().textContent;
      btn().click();
      await new Promise((r) => setTimeout(r, 300));
      HTMLAnchorElement.prototype.click = realClick;
      ESP.d.firmware.pi_image = keepPi;
      res.asked = asked.map((x) => x.action).join();
      res.went = went;
      res.modal = (document.querySelector('#zmodal-body') || {}).textContent || '';
      if (typeof closeZModal === 'function') closeZModal();
      window.post = real;
      ESP.d.firmware.repo = keep; drawEspFw();
      return res;
    });
    ok(extra.zsd && !extra.zuf && extra.puf && !extra.psd && extra.other === 1,
       W + '(5.94.1) the Zero row has SD image, the Pico row UF2, no other row: ' + JSON.stringify(extra));
    ok(/Fetch SD image/.test(extra.none) && /SD image 45 % disabled/.test(extra.fetching) && /^\s*SD image$/.test(extra.kept)
       && extra.asked === 'fw_pi_fetch' && /\?api=esp-pi-image&name=zigmon-gw-pi-9\.9\.9\.img\.gz/.test(extra.went) && /cdcdcd/.test(extra.modal),
       W + '(5.94.2) SD image: fetched into ZIGMon, how far, then downloaded from ZIGMon with its SHA-256: ' + JSON.stringify(extra).slice(0, 500));
    // (5.88) the Firmware card shows every batch ended in the last 10 minutes at once, not one ended at a time
    const ended = await p.evaluate(() => {
      const now = Math.floor(Date.now() / 1000), keep = ESP.d.firmware.batches;
      const it = (n) => ({id: n, name: n, from: '1.0.1', to: '1.0.2', state: 'done', done: true});
      const mk = (id) => ({id: id, kind: 'update', version: '1.0.2', chip: 'esp32s3', by: 'pin', done: true, ended: now - 5, items: [it('GW-' + id)]});
      ESP.d.firmware.batches = [mk('e1'), mk('e2'), Object.assign(mk('e3'), {dismissed: true}), Object.assign(mk('e4'), {ended: now - 3600})];
      drawEspFw();
      const out = Array.from(document.querySelectorAll('#esp-fw-host .espfw-batch')).map((x) => x.dataset.batch);
      ESP.d.firmware.batches = keep; drawEspFw();
      return out;
    });
    ok(ended.join() === 'e1,e2', W + 'every batch ended lately on the card (a cleared one and an old one not): ' + ended);
    // (5.86.1) only what is being sent spins; one waiting its turn says so; a radio's update is not the firmware's
    const bd = await p.evaluate(() => {
      const base = {enabled: true, online: true, key_set: true};
      const w = (g) => espGwBadges(Object.assign({}, base, g)).map((b) => b[0] + ':' + b[1]);
      return {queued: w({fw: {job: {state: 'queued', done: false, kind: 'update'}}}),
              sending: w({fw: {job: {state: 'sending', done: false, kind: 'update'}}}),
              radioQ: w({fw: {job: {state: 'queued', done: false, kind: 'radio'}}, radio_fw: {job: {state: 'queued', done: false, kind: 'radio'}}}),
              radioI: w({fw: {job: {state: 'installing', done: false, kind: 'radio'}}, radio_fw: {job: {state: 'installing', done: false, kind: 'radio'}}})};
    });
    ok(bd.queued.join() === 'wait:Update queued' && bd.sending.join() === 'busy:Updating' && bd.radioQ.join() === 'wait:Radio queued'
      && bd.radioI.join() === 'busy:Radio updating', W + 'the update badges: ' + JSON.stringify(bd));
    await wait(300);
    // ---- Update...: the dialog, a downgrade warned, then the progress
    await p.click('#esp-fw-host .espfw-h .btn.primary');
    await p.waitForSelector('#zmodal .espfw-pick .espfw-gw');
    const ids = await p.evaluate(() => Array.from(document.querySelectorAll('#zmodal .espfw-sel option')).map(o => [o.value, o.textContent]));
    const v103 = (ids.find(x => /^1\.0\.3 · esp32s3/.test(x[1])) || [])[0];
    const v109 = (ids.find(x => /^1\.0\.9 · esp32s3/.test(x[1])) || ids.find(x => /^1\.0\.8 · esp32s3/.test(x[1])) || [])[0];
    const att = await p.evaluate(a => { const r = document.querySelector('#zmodal .espfw-gw[data-gw="' + a + '"]'); return r && r.className + ' ' + r.textContent; }, cfg.att);
    ok(att && / off/.test(att) && /cannot be updated remotely|an esp32c3/.test(att), W + 'the attic gateway offered: ' + att);
    await p.selectOption('#zmodal .espfw-sel', v103);
    await p.check('#zmodal .espfw-gw[data-gw="' + cfg.hall + '"] input');
    await wait(200);
    const dw = await p.evaluate(() => { const w = document.querySelector('#zmodal .espfw-down'); return w && !w.hidden ? w.textContent : ''; });
    ok(/A downgrade: 1\.0\.3 is older than what Hall/.test(dw), W + 'the downgrade warning: ' + dw);
    await modalShot('update-dialog-downgrade');
    await p.selectOption('#zmodal .espfw-sel', v109);
    await p.click('#zmodal .espfw-pick-tools .btn');
    await wait(200);
    const picked = await p.evaluate(() => Array.from(document.querySelectorAll('#zmodal .espfw-gw input:checked')).length);
    ok(picked === (vw[2] === 'desktop' ? 1 : 0), W + '"all with an older version" picked ' + picked);
    await modalShot('update-dialog');
    if (vw[2] === 'desktop') {
      await p.click('#zmodal-foot .btn.primary');
      await p.waitForSelector('#zmodal .espfw-batch', {timeout: 10000});
      const live = await p.waitForFunction(() => { const s = document.querySelector('#zmodal .espfw-st'); return s && /Sending \d+%/.test(s.textContent) ? s.textContent : null; }, null, {timeout: 10000}).then(h => h.jsonValue(), () => '');
      ok(/Sending/.test(live), W + 'the live progress: ' + live);
      await modalShot('update-progress');
      const done = await p.waitForFunction(() => { const s = document.querySelector('#zmodal .espfw-st'); return s && /Installed|Failed|Rolled/.test(s.textContent) ? s.textContent : null; }, null, {timeout: 40000}).then(h => h.jsonValue(), () => '');
      ok(done === 'Installed', W + 'the update from the page: ' + done);
      await modalShot('update-done');
      await p.click('#zmodal-x');
      await wait(1500);
      await shot('firmware-section-after', '#esp-fw-host .espfw');
    } else {
      await p.click('#zmodal-x');
    }
    // ---- Configuration
    await p.evaluate(() => { espGwOpen(document.querySelector('#esp-host .esp-gwt').dataset.gw); document.querySelector('#esp-sheet .esp-cfg-btn').click(); espSheetClose(); });
    await p.waitForSelector('#zmodal .espcfg-tabs', {timeout: 15000});
    await wait(300);
    const tabs = await p.evaluate(() => Array.from(document.querySelectorAll('#zmodal .espcfg-tab')).map(t => t.dataset.tab));
    ok(JSON.stringify(tabs) === JSON.stringify(['net', 'time', 'led', 'yeelock', 'system', '_actions', '_templates']), W + 'the tabs: ' + tabs);
    const net = await p.evaluate(() => {
      const f = k => document.querySelector('#zmodal .espcfg-f[data-key="' + k + '"]');
      const sec = f('wifi_password').querySelector('input');
      return {types: Array.from(document.querySelectorAll('#zmodal .espcfg-f')).map(x => x.className.replace('espcfg-f espcfg-', '')),
              secret: sec.type + ' ' + sec.value + ' ' + sec.placeholder, dhcp: !!f('dhcp').querySelector('.sw input:checked'),
              tx: f('tx_power').querySelector('input').type};
    });
    ok(net.secret === 'password  set ••pw - type to change', W + 'the secret field: ' + net.secret);
    ok(net.dhcp && net.tx === 'number' && net.types.indexOf('ip') >= 0 && net.types.indexOf('bool') >= 0, W + 'the fields by type: ' + JSON.stringify(net));
    await modalShot('config-network');
    await p.fill('#zmodal .espcfg-f[data-key="dns1"] input', 'nope');
    await p.fill('#zmodal .espcfg-f[data-key="tx_power"] input', '50');
    await p.click('#zmodal .espcfg-bar .btn.primary');
    const err = await p.waitForFunction(() => { const e = document.querySelector('#zmodal .espcfg-f.bad[data-key="dns1"] .espcfg-err'); return e && e.textContent ? e.textContent : null; }, null, {timeout: 8000}).then(h => h.jsonValue(), () => '');
    ok(/IP address/.test(err), W + 'the error under its field: ' + err);
    const txe = await p.evaluate(() => (document.querySelector('#zmodal .espcfg-f.bad[data-key="tx_power"] .espcfg-err') || {}).textContent);
    ok(/at most 19.5/.test(txe || ''), W + 'the second error: ' + txe);
    await modalShot('config-errors');
    if (vw[2] === 'desktop') {
      await p.fill('#zmodal .espcfg-f[data-key="dns1"] input', '1.0.0.1');
      await p.fill('#zmodal .espcfg-f[data-key="tx_power"] input', '17');
      await p.click('#zmodal .espcfg-bar .btn.primary');
      const pend = await p.waitForSelector('#zmodal .espcfg-pend', {timeout: 8000}).then(() => true, () => false);
      ok(pend, W + 'the safe apply countdown');
      await wait(1200);
      await modalShot('config-countdown');
    }
    await p.click('#zmodal .espcfg-tab[data-tab="time"]');
    await wait(200);
    await modalShot('config-time');
    // the bulk dialog of a section
    await p.click('#zmodal .espcfg-bar .btn:not(.primary)');
    await p.waitForSelector('#zmodal .espcfg-pickf');
    await modalShot('config-bulk');
    await p.click('#zmodal-x');
    // actions, templates
    await p.evaluate(() => { espGwOpen(document.querySelector('#esp-host .esp-gwt').dataset.gw); document.querySelector('#esp-sheet .esp-cfg-btn').click(); espSheetClose(); });
    await p.waitForSelector('#zmodal .espcfg-tabs', {timeout: 15000});
    await p.click('#zmodal .espcfg-tab[data-tab="_actions"]');
    await wait(200);
    const acts = await p.evaluate(() => Array.from(document.querySelectorAll('#zmodal .espcfg-act b')).map(x => x.textContent));
    ok(['Reboot', 'Sync time', 'Identify', 'Network tests', 'Show log', 'Reset web password', 'Factory reset', 'Unpair'].every(a => acts.indexOf(a) >= 0), W + 'the actions: ' + acts);
    await modalShot('config-actions');
    await p.click('#zmodal .espcfg-tab[data-tab="_templates"]');
    await wait(200);
    await modalShot('config-templates');
    // the log
    await p.click('#zmodal .espcfg-tab[data-tab="_actions"]');
    await p.evaluate(() => Array.from(document.querySelectorAll('#zmodal .espcfg-act')).find(x => /Show log/.test(x.textContent)).click());
    const logl = await p.waitForFunction(() => { const pre = document.querySelector('#zmodal .esplog-pre'); return pre && /https: listening/.test(pre.textContent) ? pre.textContent : null; }, null, {timeout: 8000}).then(h => h.jsonValue(), () => '');
    ok(/https: listening/.test(logl), W + 'the log: ' + logl.slice(0, 80));
    await modalShot('log');
    // the web password, made by the gateway and shown once
    await p.evaluate(() => { espGwOpen(document.querySelector('#esp-host .esp-gwt').dataset.gw); document.querySelector('#esp-sheet .esp-cfg-btn').click(); espSheetClose(); });
    await p.waitForSelector('#zmodal .espcfg-tabs');
    await p.click('#zmodal .espcfg-tab[data-tab="_actions"]');
    await p.evaluate(() => Array.from(document.querySelectorAll('#zmodal .espcfg-act')).find(x => /Reset web password/.test(x.textContent)).click());
    await p.waitForSelector('#zmodal .espcfg-seg');
    await modalShot('password-reset');
    await p.click('#zmodal-foot .btn.primary');
    const pw = await p.waitForFunction(() => { const c = document.querySelector('#zmodal .espcfg-pw'); return c && c.textContent ? c.textContent : null; }, null, {timeout: 8000}).then(h => h.jsonValue(), () => '');
    ok(pw.length >= 8, W + 'the password shown once: ' + pw.length);
    await modalShot('password-once');
    await p.click('#zmodal-foot .btn.primary');
    await wait(200);
    const left = await p.evaluate(pw => document.documentElement.outerHTML.indexOf(pw) >= 0 || JSON.stringify(ESP.d).indexOf(pw) >= 0, pw);
    ok(pw && !left, W + 'the password left in the page after it closed');
    // the factory reset: the name to type (not done)
    await p.evaluate(() => { espGwOpen(document.querySelector('#esp-host .esp-gwt').dataset.gw); document.querySelector('#esp-sheet .esp-cfg-btn').click(); espSheetClose(); });
    await p.waitForSelector('#zmodal .espcfg-tabs');
    await p.click('#zmodal .espcfg-tab[data-tab="_actions"]');
    await p.evaluate(() => Array.from(document.querySelectorAll('#zmodal .espcfg-act')).find(x => /Factory reset/.test(x.textContent)).click());
    await p.waitForSelector('#zmodal .esp-certbad');
    await p.fill('#zmodal input', 'Garage');
    await p.click('#zmodal-foot .btn.danger');
    await wait(500);
    const said = await p.evaluate(() => (document.querySelector('#zmodal .zm-said') || {}).textContent || '');
    ok(/type Hall to confirm/.test(said), W + 'the factory reset with the wrong name: ' + said);
    await modalShot('factory-reset');
    await p.click('#zmodal-x');
    // nothing secret on the page
    const html = await p.evaluate(() => document.documentElement.outerHTML + JSON.stringify(ESP.d || {}));
    ok(cfg.keys.every(k => html.indexOf(k) < 0) && html.indexOf('hunter22ab') < 0 && html.indexOf('n3w-s3cret-pw') < 0, W + 'a secret on the page');
    ok(!errors.length, W + 'page errors: ' + errors.join(' | '));
    await ctx.close();
  }
  await b.close();
  console.log(JSON.stringify(out));
})().catch(e => { out.bad.push('the script: ' + String(e && e.stack || e).slice(0, 600)); console.log(JSON.stringify(out)); process.exit(0); });
