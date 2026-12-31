// The page half of test/review590_audio_ui.py: the Audio tab (design D, the mixing desk) at a desktop's width and a
// phone's, in one of the stages the Python half set up (off, viewer, on). Prints one JSON line: {bad, said, checked}.
const { chromium } = require('playwright');
const cfg = JSON.parse(process.env.H_CFG);
const shots = process.env.H_SHOTS || '';
const wait = ms => new Promise(r => setTimeout(r, ms));
const out = {bad: [], said: [], checked: 0};
const ok = (cond, what) => { out.checked++; if (!cond) out.bad.push(what); return cond; };
const shot = async (p, name, full) => {
  if (!shots) return;
  try {
    if (full) {
      const vs = p.viewportSize();
      await p.evaluate(() => { window.scrollTo(0, 0); document.querySelectorAll('section.panel, body, html').forEach(x => { x.scrollTop = 0; }); });
      const h = await p.evaluate(() => { const s = document.getElementById('tab-audio'); return Math.ceil(s.scrollHeight + s.getBoundingClientRect().top + 30); });
      await p.setViewportSize({width: vs.width, height: Math.max(vs.height, h)});
      await wait(500);
      await p.screenshot({path: shots + '/' + name});
      await p.setViewportSize(vs);
      await wait(300);
    } else await p.screenshot({path: shots + '/' + name});
    out.said.push('shot ' + name);
  }
  catch (e) { out.said.push('no shot ' + name + ': ' + e); }
};
// nothing in the tab cut short: no ellipsis anywhere, no text box narrower than its words, nothing wider than the window
const clipped = p => p.evaluate(() => {
  const bad = [];
  const root = document.getElementById('tab-audio');
  root.querySelectorAll('*').forEach(e => {
    if (!e.getClientRects().length) return;
    const cs = getComputedStyle(e);
    if (cs.textOverflow === 'ellipsis' && e.tagName !== 'INPUT' && e.tagName !== 'SELECT') bad.push('ellipsis on ' + e.tagName + '.' + e.className);
    const own = Array.from(e.childNodes).some(n => n.nodeType === 3 && n.textContent.trim());
    if (!own || e.closest('.aud-strips') && e.closest('.aud-strip') === null) return;
    if (/^(hidden|clip|auto|scroll)$/.test(cs.overflowX) && e.scrollWidth > e.clientWidth + 1 && e.tagName !== 'SELECT'
        && e.tagName !== 'INPUT' && e.tagName !== 'OPTION')
      bad.push('clipped ' + e.tagName + '.' + e.className + ' "' + e.textContent.trim().slice(0, 40) + '" ' + e.scrollWidth + '>' + e.clientWidth);
  });
  // the words of every strip, pad, route and row inside its own box
  root.querySelectorAll('.aud-nm b, .aud-nm small, .aud-pad .bot b, .aud-route b, .aud-tr .src, .aud-lcd, .aud-b, .aud-key span').forEach(e => {
    if (!e.getClientRects().length) return;
    const r = e.getBoundingClientRect(), box = e.parentElement.getBoundingClientRect();
    if (r.right > box.right + 1.5 && getComputedStyle(e.parentElement).overflowX !== 'visible')
      bad.push('sticks out ' + e.className + ' "' + e.textContent.trim().slice(0, 30) + '"');
    if (e.scrollWidth > e.clientWidth + 1 && getComputedStyle(e).display !== 'inline') bad.push('wider than its box: "' + e.textContent.trim().slice(0, 30) + '"');
  });
  const wide = document.documentElement.scrollWidth > window.innerWidth + 1;
  return {bad: bad.slice(0, 12), wide, sw: document.documentElement.scrollWidth, iw: window.innerWidth};
});
let b = null;
(async () => {
  b = await chromium.launch({args: ['--autoplay-policy=no-user-gesture-required']});
  const sizes = cfg.stage === 'viewer' ? [[1440, 900, 'desktop']] : [[1440, 900, 'desktop'], [390, 844, 'phone']];
  for (const vw of sizes) {
    const ctx = await b.newContext({viewport: {width: vw[0], height: vw[1]}, colorScheme: 'dark', deviceScaleFactor: 2,
                                    timezoneId: 'Europe/Prague'});
    const p = await ctx.newPage();
    const errors = [], asked = [], live = [];
    p.on('pageerror', e => errors.push(String(e.stack || e).slice(0, 600)));
    p.on('request', r => {
      const u = r.url();
      if (/[?&]api=audio(-status|-live|-do)?(&|$)/.test(u)) asked.push([Date.now(), u.replace(/^.*\?/, '')]);
      if (/[?&]api=audio-live(&|$)/.test(u)) live.push(Date.now());
    });
    p.on('dialog', d => d.dismiss());
    p.setDefaultTimeout(15000);
    await p.goto(cfg.base + '/');
    const who = cfg.stage === 'viewer' ? {name: 'vera', password: 'vera pass 1234'} : {name: 'owner', password: 'owner pass 12'};
    await p.evaluate(async w => fetch('?api=login', {method: 'POST', credentials: 'same-origin',
      headers: {'Content-Type': 'application/json'}, body: JSON.stringify(w)}), who);
    await p.goto(cfg.base + '/');
    await p.waitForFunction(() => window.STATE && STATE.status, null, {timeout: 20000});
    await wait(400);
    const V = vw[2] + ' ' + cfg.stage + ': ';
    const tabs = await p.evaluate(() => Array.from(document.querySelectorAll('.tabs button[data-tab]')).filter(x => !x.hidden).map(x => x.dataset.tab));
    if (cfg.stage === 'off' || cfg.stage === 'viewer') {
      ok(tabs.indexOf('audio') < 0, V + 'no Audio tab: ' + tabs.join(','));
      await p.goto(cfg.base + '/index.php#audio');
      await p.waitForFunction(() => window.STATE && STATE.status && STATE.tab === 'audio', null, {timeout: 20000});
      await wait(1500);
      const st = await p.evaluate(() => ({off: !document.getElementById('aud-offstate').hidden, main: !document.getElementById('aud-main').hidden,
        text: document.getElementById('aud-offstate').textContent, btn: !!document.getElementById('aud-switch-on')}));
      ok(st.off && !st.main, V + 'the off state: ' + JSON.stringify(st).slice(0, 200));
      if (cfg.stage === 'off') ok(/The Audio tab is off/.test(st.text) && st.btn, V + 'it says it is off and offers to switch it on');
      else ok(/for an administrator/.test(st.text) && !st.btn, V + 'a viewer is told it is an administrator\'s');
      ok(asked.length === 0, V + 'asked the daemon: ' + asked.map(a => a[1]).join(' '));
      if (cfg.stage === 'off') {
        const set = await p.evaluate(() => { showTab('control'); showControlSection('dev-audio');
          return new Promise(r => setTimeout(() => { const k = document.querySelector('[data-k="audio"]');
            const d = document.querySelector('[data-k="audio_recordings_days"]');
            r({found: !!k, on: k ? !!k.checked : null, sec: k ? (k.closest('[data-sec]') || {}).dataset.sec : '', days: d ? d.value : null}); }, 600)); });
        ok(set.found && set.on === false && set.sec === 'dev-audio' && set.days === '30', V + 'the switch on Settings -> Audio (5.93.1): ' + JSON.stringify(set));
      }
      ok(!errors.length, V + 'page errors: ' + errors.join(' | '));
      await ctx.close();
      continue;
    }
    // ---- on --------------------------------------------------------------------------------------------------
    const order = await p.evaluate(() => { const a = document.getElementById('tab-btn-audio'); return a && a.previousElementSibling ? a.previousElementSibling.dataset.tab : ''; });
    ok(tabs.indexOf('audio') > 0 && order === 'mqtt' && tabs[tabs.indexOf('audio') - 1] === 'mqtt', V + 'the Audio tab right after MQTT: ' + tabs.join(','));
    await wait(1500);
    ok(asked.length === 0, V + 'asked while the Overview was shown: ' + asked.length);
    await p.click('.tabs button[data-tab="audio"]');
    await p.waitForFunction(() => document.querySelectorAll('#aud-strips .aud-strip').length >= 4 && document.querySelectorAll('#aud-pads .aud-pad').length >= 11
      && document.querySelectorAll('#aud-rows .aud-tr').length >= 6, null, {timeout: 20000}).catch(async e => {
      const st = await p.evaluate(() => ({strips: document.querySelectorAll('#aud-strips .aud-strip').length, pads: document.querySelectorAll('#aud-pads .aud-pad').length,
        rows: document.querySelectorAll('#aud-rows .aud-tr').length, err: AUD.err, off: AUD.off, data: !!AUD.data, main: document.getElementById('aud-main').hidden,
        offtext: document.getElementById('aud-offstate').textContent.slice(0, 200)}));
      throw new Error('the desk did not come: ' + JSON.stringify(st) + ' errors: ' + errors.join(' | ') + ' asked: ' + asked.map(a => a[1]).join(' '));
    });
    await wait(2600);
    const desk = await p.evaluate(() => {
      const strips = Array.from(document.querySelectorAll('#aud-strips .aud-strip'));
      const one = s => ({name: (s.querySelector('.aud-nm b') || {}).textContent, sub: (s.querySelector('.aud-nm small') || {}).textContent,
        lcd: (s.querySelector('.aud-lcd') || {}).textContent, led: (s.querySelector('.aud-led') || {}).className,
        keys: Array.from(s.querySelectorAll('.aud-key')).map(k => k.textContent + (k.disabled ? '(off)' : '')),
        fader: !!s.querySelector('.aud-fader[role=slider]'), lit: s.querySelectorAll('.aud-vcol i.g, .aud-vcol i.y, .aud-vcol i.r').length,
        peer: (s.querySelector('.aud-peer') || {}).textContent});
      return {strips: strips.map(one), master: strips[strips.length - 1].classList.contains('aud-master'),
        sum: document.getElementById('aud-sum').textContent, siren: !!document.getElementById('aud-siren'),
        pads: Array.from(document.querySelectorAll('#aud-pads .aud-pad')).map(x => (x.querySelector('.bot b') || x.querySelector('b') || {}).textContent),
        knobs: document.querySelectorAll('#aud-cue .aud-knob[role=slider]').length,
        routes: Array.from(document.querySelectorAll('#aud-routes .aud-route')).map(r => r.textContent + (r.disabled ? '(off)' : '')),
        days: Array.from(document.querySelectorAll('#aud-rows .aud-dh')).map(x => x.textContent),
        rows: document.querySelectorAll('#aud-rows .aud-tr').length, qs: !!document.querySelector('#aud-tape .qs .qs-f'),
        note: document.getElementById('aud-tape-note').textContent, hash: location.hash};
    });
    const S = n => desk.strips.find(s => s.name === n) || {};
    ok(desk.strips.length === 4 && desk.master && desk.siren, V + 'three strips and the Master: ' + desk.strips.map(s => s.name).join(','));
    ok(vw[2] === 'phone' ? S('Hall gateway').fader && S('Hall gateway').keys.length === 3 : /^▶ DOORBELL CHIME\s+P2/.test(S('Hall gateway').lcd) && /NEXT: Notification ping · Countdown beeps/.test(S('Hall gateway').lcd)
       && S('Hall gateway').sub === 'ESP32 · BT speaker' && /Fake BT speaker/.test(S('Hall gateway').peer) && /Connected/.test(S('Hall gateway').peer)
       && S('Hall gateway').keys.join() === 'Stop,Skip,Mute' && S('Hall gateway').fader, V + 'the hall strip: ' + JSON.stringify(S('Hall gateway')));
    ok(/^● LIVE/.test(S('Lounge gateway').lcd) && /16 kHz mono/.test(S('Lounge gateway').lcd) && /NOT RECORDING/.test(S('Lounge gateway').lcd)
       && S('Lounge gateway').sub === 'ESP32 · BT headphones' && /Living room TV/.test(S('Lounge gateway').peer)
       && S('Lounge gateway').keys.join() === 'Listen,Rec,End' && !S('Lounge gateway').fader && S('Lounge gateway').lit > 4
       && /\bp\b/.test(S('Lounge gateway').led), V + 'the lounge strip (heard live, VU lit): ' + JSON.stringify(S('Lounge gateway')));
    ok(/^■ IDLE/.test(S('Garage gateway').lcd) && /MIC\s+-52 dBFS/.test(S('Garage gateway').lcd) && S('Garage gateway').sub === 'ESP32-S3 · I2S out + mic'
       && /Wired/.test(S('Garage gateway').peer) && S('Garage gateway').keys.join() === 'Test,Rec,Listen', V + 'the garage strip: ' + JSON.stringify(S('Garage gateway')));
    ok(new RegExp('OUT 2 · IN 2 · PLAYING ' + (vw[2] === 'desktop' ? 1 : 0) + ' · LIVE 1').test(desk.sum) && /Fake BT speaker ✓/.test(desk.sum) && /Living room TV ✓/.test(desk.sum), V + 'the summary: ' + desk.sum);
    ok(desk.pads.slice(0, 6).join('|') === 'Siren wail|Siren yelp|Alarm beep|Doorbell chime|Notification ping|Countdown beeps'
       && desk.pads.indexOf('Dog bark') >= 0 && desk.pads.indexOf('Morning playlist') >= 0 && /Drop files to make new pads/.test(desk.pads[desk.pads.length - 1] || ''),
       V + 'the pads: ' + desk.pads.join('|'));
    ok(desk.knobs === 3 && desk.routes.length === 3 && /Hall gateway.*ON/.test(desk.routes[0]) && /Lounge gateway.*input only.*\(off\)/.test(desk.routes[1])
       && /Garage gateway.*wired.*ON/.test(desk.routes[2]), V + 'the cue: ' + JSON.stringify(desk.routes));
    const nrec = vw[2] === 'desktop' ? 7 : 6;
    ok(desk.days.length === (vw[2] === 'desktop' ? 3 : 2) && /today/i.test(desk.days[0]) && /yesterday/i.test(desk.days[1]) && desk.rows === nrec && desk.qs
       && new RegExp('^' + nrec + ' · .* · this server( only)?( · |$)').test(desk.note) && desk.hash === '#audio', V + 'the tape log: ' + JSON.stringify([desk.days, desk.rows, desk.note]));
    const c1 = await clipped(p);
    ok(!c1.bad.length && !c1.wide, V + 'nothing cut or too wide: ' + JSON.stringify(c1));
    await shot(p, vw[2] + '-audio.png', true);
    // the cue: a pad clicked is the cue (and heard here); PLAY goes to the routed outputs
    await p.click('#aud-pads .aud-pad[data-sound="b-siren-wail"]');
    await wait(300);
    const cue = await p.evaluate(() => ({lcd: document.getElementById('aud-cue-lcd').textContent,
      hot: Array.from(document.querySelectorAll('#aud-pads .aud-pad.hot')).map(x => x.dataset.sound), prev: !!AUD.prev}));
    ok(/CUE 01\s+SIREN WAIL\s+0:08/.test(cue.lcd) && /HALL \+ GARAGE/.test(cue.lcd) && cue.hot.join() === 'b-siren-wail', V + 'the pad on the cue: ' + JSON.stringify(cue));
    if (vw[2] === 'desktop') {
      await p.evaluate(() => { AUD.cue.volume = 40; AUD.cue.priority = 1; AUD.cue.repeat = 'once'; audPaintCue(); });
      // a knob turned by the keys
      await p.focus('#aud-cue .aud-knob[aria-label="Priority"]');
      await p.keyboard.press('ArrowUp'); await p.keyboard.press('ArrowDown');
      const pr = await p.evaluate(() => AUD.cue.priority);
      ok(pr === 1, V + 'the priority knob by the keys: ' + pr);
      await p.click('#aud-play');
      await wait(1200);
      // a pad dragged onto a strip plays there
      await p.evaluate(() => {
        const pad = Array.from(document.querySelectorAll('#aud-pads .aud-pad')).find(x => (x.querySelector('.bot b') || {}).textContent === 'Dog bark');
        const strip = document.querySelector('#aud-strips .aud-strip[data-gw="' + AUD.gws.find(g => g.name === 'Hall gateway').id + '"]');
        const dt = new DataTransfer();
        pad.dispatchEvent(new DragEvent('dragstart', {dataTransfer: dt, bubbles: true}));
        strip.dispatchEvent(new DragEvent('dragover', {dataTransfer: dt, bubbles: true, cancelable: true}));
        strip.dispatchEvent(new DragEvent('drop', {dataTransfer: dt, bubbles: true, cancelable: true}));
      });
      await wait(1200);
      // a file dropped on the pads becomes a pad
      await p.evaluate(() => {
        const n = 22050, buf = new ArrayBuffer(44 + n * 2), v = new DataView(buf);
        const w = (o, s) => { for (let i = 0; i < s.length; i++) v.setUint8(o + i, s.charCodeAt(i)); };
        w(0, 'RIFF'); v.setUint32(4, 36 + n * 2, true); w(8, 'WAVEfmt '); v.setUint32(16, 16, true); v.setUint16(20, 1, true); v.setUint16(22, 1, true);
        v.setUint32(24, 22050, true); v.setUint32(28, 44100, true); v.setUint16(32, 2, true); v.setUint16(34, 16, true); w(36, 'data'); v.setUint32(40, n * 2, true);
        for (let i = 0; i < n; i++) v.setInt16(44 + i * 2, Math.round(12000 * Math.sin(i / 8) * Math.exp(-i / 9000)), true);
        const dt = new DataTransfer();
        dt.items.add(new File([buf], 'Fake ringtone.wav', {type: 'audio/wav'}));
        const grid = document.getElementById('aud-pads');
        grid.dispatchEvent(new DragEvent('dragover', {dataTransfer: dt, bubbles: true, cancelable: true}));
        grid.dispatchEvent(new DragEvent('drop', {dataTransfer: dt, bubbles: true, cancelable: true}));
      });
      await p.waitForFunction(() => Array.from(document.querySelectorAll('#aud-pads .aud-pad .bot b')).some(x => x.textContent === 'Fake ringtone'), null, {timeout: 15000});
      ok(true, 'the dropped file is a pad');
      // the siren, held
      const sb = await p.$('#aud-siren');
      await sb.scrollIntoViewIfNeeded();
      const bb = await sb.boundingBox();
      await p.mouse.move(bb.x + bb.width / 2, bb.y + bb.height / 2);
      await p.mouse.down(); await wait(1000); await p.mouse.up();
      await p.waitForFunction(() => AUD.siren === true && document.getElementById('aud-siren').classList.contains('on'), null, {timeout: 8000}).catch(() => {});
      const sir = await p.evaluate(() => ({on: AUD.siren, t: document.getElementById('aud-siren-t').textContent,
        m: (document.querySelector('.aud-master .aud-lcd') || {}).textContent}));
      ok(sir.on && /Sounding/.test(sir.t) && /SIREN SOUNDING/.test(sir.m), V + 'the siren sounds: ' + JSON.stringify(sir));
      await shot(p, 'desktop-audio-siren.png', false);
      // a short tap is no siren
      await p.click('#aud-stopall');
      await p.waitForFunction(() => AUD.siren === false, null, {timeout: 8000}).catch(() => {});
      ok(await p.evaluate(() => !AUD.siren), V + 'Stop all ended the siren');
      // the recordings: the search box, its suggestions
      await p.fill('#aud-q', 'gateway:garage trigger:rule');
      await wait(200);
      let f = await p.evaluate(() => ({found: document.getElementById('aud-found').textContent, rows: document.querySelectorAll('#aud-rows .aud-tr').length}));
      ok(f.rows === 5 && /5 found/.test(f.found), V + 'gateway:garage trigger:rule: ' + JSON.stringify(f));
      await p.fill('#aud-q', 'date:yesterday');
      await wait(200);
      f = await p.evaluate(() => document.querySelectorAll('#aud-rows .aud-tr').length);
      ok(f === 3, V + 'date:yesterday: ' + f);
      await p.fill('#aud-q', '"Door open" OR length:5:00');
      await wait(200);
      f = await p.evaluate(() => document.querySelectorAll('#aud-rows .aud-tr').length);
      ok(f === 2, V + 'a phrase OR length: ' + f);
      await p.fill('#aud-q', '');
      await p.focus('#aud-q');
      await p.keyboard.press('Control+Space');
      await wait(400);
      const sug = await p.evaluate(() => { const s = document.querySelector('.qs-sug, .qs-pop, [class*="qs-sug"]'); return s ? s.textContent : ''; });
      ok(/gateway/.test(sug) && /trigger/.test(sug) && /rule/.test(sug) && /date/.test(sug) && /length/.test(sug), V + 'the suggestions name the fields: ' + sug.slice(0, 200));
      await p.keyboard.press('Escape');
      // play a recording inline, then delete one after the question
      await p.click('#aud-rows .aud-tr .acts .aud-ib');
      await wait(600);
      ok(await p.evaluate(() => !!AUD.rec && !!document.querySelector('#aud-rows .aud-tr.on')), V + 'a recording plays inline');
      await shot(p, 'desktop-audio-tape.png', false);
      const before = await p.evaluate(() => document.querySelectorAll('#aud-rows .aud-tr').length);
      await p.click('#aud-rows .aud-tr:last-child .aud-ib.danger');
      await p.waitForSelector('#zmodal:not([hidden])');
      await p.click('#zmodal .btn.danger');
      await p.waitForFunction(n => document.querySelectorAll('#aud-rows .aud-tr').length === n - 1, before, {timeout: 8000}).catch(() => {});
      ok(await p.evaluate(n => document.querySelectorAll('#aud-rows .aud-tr').length === n - 1, before), V + 'a recording deleted after the question');
      // the gateways' cards: the audio module's icon and state; the board's name
      const card = await p.evaluate(() => ({ic: ESP_MOD_IC.audio, svg: !!ESP_SVG.speaker, st: espAudioState({entities: [{id: 'audio.state', state: {value: 'playing'}}]}),
        about: ESP_MOD.audio || ''}));
      ok(card.ic === 'speaker' && card.svg && card.st === 'playing' && /Audio tab/.test(card.about), V + 'the audio module on the cards: ' + JSON.stringify(card));
      // the rule editor's audio actions
      const ed = await p.evaluate(() => {
        const o = doOptionsFor(STATE.status, 'audio:*', '').map(x => x[0]);
        const box = setValueBox(STATE.status, null, function () {});
        box.refresh('audio:*', 'sound:');
        const sel = box.querySelectorAll('select').length, num = box.querySelectorAll('input[type=number]').length;
        const box2 = setValueBox(STATE.status, null, function () {});
        box2.refresh('audio:*', 'record:45');
        return {o, sel, num, rec: (box2.querySelector('input') || {}).value, lab: doLabel('sound:b-siren-wail;p=3;r=loop'),
                lab2: doLabel('sound:b-ping;v=50;p=1;r=n2'), lab3: doLabel('record:30'),
                tgt: targetOptions(STATE.status, '').filter(x => /^audio:/.test(x[0])).map(x => x[1])};
      });
      // (5.93.3) a sound is one coloured line that opens a popover: no selects, no number boxes in the row
      ok(ed.o.indexOf('sound:b-siren-wail;p=3;r=loop') >= 0 && ed.o.indexOf('stop-sound') >= 0 && ed.o.indexOf('record:') >= 0 && ed.sel === 0
         && ed.num === 0 && ed.rec === '45' && /siren until stopped/.test(ed.lab) && /play “Notification ping” 2 times, P1, 50 %/.test(ed.lab2)
         && /record 30 s/.test(ed.lab3) && ed.tgt.length === 4 && /Every audio output/.test(ed.tgt[0]), V + 'the rule editor: ' + JSON.stringify(ed));
      // (5.96.4) the seconds to record: one line, the number and its "s" side by side, the box inline
      const rec = await p.evaluate(() => {
        const host = document.createElement('div');
        host.style.cssText = 'position:fixed;left:12px;top:60px;width:420px;display:flex;align-items:center;gap:6px';
        const box = setValueBox(STATE.status, null, function () {});
        host.appendChild(box);
        document.body.appendChild(host);
        box.refresh('audio:*', 'record:30');
        const n = box.querySelector('input[type=number]'), s = box.querySelector('.aud-pick .muted');
        const r = {boxed: box.classList.contains('boxed'), w: n ? n.getBoundingClientRect().width : 0,
          same: n && s ? Math.abs(n.getBoundingClientRect().top + n.getBoundingClientRect().height / 2 - (s.getBoundingClientRect().top + s.getBoundingClientRect().height / 2)) < 6 : false};
        host.remove();
        return r;
      });
      ok(rec.boxed && rec.same && rec.w > 40 && rec.w < 110, V + 'the record seconds on one line beside the choice: ' + JSON.stringify(rec));
      // (5.96.4) every kind of target under its own heading, with its own icon: nothing but sockets among the sockets
      const tg = await p.evaluate(() => {
        const st = Object.assign({}, STATE.status, {
          plugs: [{name: 'Plug-A', id: 'pa', role: 'plug', online: true}, {name: 'Plug-B', id: 'pb', role: 'plug', online: true},
                  {name: 'Lamp-A', id: 'la', role: 'light', online: true}, {name: 'Lamp-B', id: 'lb', role: 'light', online: true}],
          switch_targets: [{value: 'esp:aaaaaaaaaaaa:lock.door', name: 'Door', kind: 'switch', online: true, esp: {type: 'lock'}},
                           {value: 'esp:aaaaaaaaaaaa:light.desk', name: 'Desk', kind: 'number', online: true, esp: {type: 'light'}},
                           {value: 'audio:*', kind: 'audio', name: 'Every audio output', online: true},
                           {value: 'audio:bbbbbbbbbbbb', kind: 'audio', name: 'GW (audio)', online: true},
                           {value: 'zb:sw1', name: 'Wall switch', kind: 'switch', online: true}],
          tells: [{key: 'weather', title: 'The weather'}], scenes: [{id: 's1', name: 'Evening'}]});
        const opts = targetOptions(st, '');
        const g = (v) => { const o = opts.filter(x => x[0] === v)[0]; return o ? [optionGroup(o[0], o[1]), o[1]] : null; };
        const sockets = opts.filter(o => optionGroup(o[0], o[1]) === 'Sockets').map(o => o[0]);
        return {lockIc: g('esp:aaaaaaaaaaaa:lock.door')[1].indexOf(ICON.lock) === 0, lightIc: g('esp:aaaaaaaaaaaa:light.desk')[1].indexOf(ICON.light) === 0,
                sockets, lock: g('esp:aaaaaaaaaaaa:lock.door'), light: g('esp:aaaaaaaaaaaa:light.desk'), audio: g('audio:*'),
                tell: g('tell:weather'), zb: g('zb:sw1'), lamp: g('Lamp-A'), scene: g('scene:s1')};
      });
      ok(tg.sockets.every(v => ['Plug-A', 'Plug-B', '*'].indexOf(v) >= 0) && tg.audio[0] === 'Audio' && tg.tell[0] === 'Ask it something'
         && tg.lamp[0] === 'Lights' && tg.zb[0] === 'Zigbee switches' && tg.scene[0] === 'Scenes'
         && tg.lockIc && tg.lightIc && /gateway/i.test(tg.lock[0]),
         V + 'every target under its own heading and icon: ' + JSON.stringify(tg));
      // (5.93.3) the popover: pads, priority, how long, volume - the action keeps its old text form
      await p.evaluate(() => {
        const host = document.createElement('div');
        host.id = 'apk-test';
        host.style.cssText = 'position:fixed;left:12px;top:120px;z-index:8000;max-width:calc(100vw - 24px)';
        window.APK_PUT = [];
        const box = setValueBox(STATE.status, null, function (v) { window.APK_PUT.push(v); });
        host.appendChild(box);
        document.body.appendChild(host);
        box.refresh('audio:*', 'sound:b-ping;v=40;p=1;r=once');
      });
      const chip = await p.evaluate(() => {
        const h = document.getElementById('apk-test'), b = h.querySelector('.apk-btn');
        return {btn: !!b, txt: b ? b.textContent : '', sel: h.querySelectorAll('select').length, num: h.querySelectorAll('input').length};
      });
      ok(chip.btn && /Notification ping/.test(chip.txt) && /P1/.test(chip.txt) && /once/.test(chip.txt) && /40 %/.test(chip.txt) && chip.sel === 0 && chip.num === 0,
         V + 'the rule row: one line for the sound: ' + JSON.stringify(chip));
      await p.click('#apk-test .apk-btn');
      await wait(300);
      const pop = await p.evaluate(() => {
        const q = document.querySelector('.apk-pop');
        if (!q) return null;
        const r = q.getBoundingClientRect();
        return {pads: q.querySelectorAll('.apk-pad').length, on: (q.querySelector('.apk-pad.on b') || {}).textContent, prio: q.querySelectorAll('.apk-seg.pr .apk-sb').length,
                rp: q.querySelectorAll('.apk-seg.rp .apk-sb').length, range: !!q.querySelector('.apk-range'), plays: q.querySelectorAll('.apk-pl').length,
                inside: r.left >= 0 && r.right <= document.documentElement.clientWidth + 1, colours: new Set(Array.from(q.querySelectorAll('.apk-pad')).map(x => x.className.split(' ')[1])).size};
      });
      ok(pop && pop.pads === (cfg.sounds || pop.pads) && pop.pads >= 6 && pop.on === 'Notification ping' && pop.prio === 4 && pop.rp === 4 && pop.range && pop.plays === pop.pads
         && pop.inside && pop.colours >= 4, V + 'the popover: ' + JSON.stringify(pop));
      if (shots) await shot(p, 'rule-audio-pop-desktop.png');
      await p.click('.apk-pop .apk-pad[data-sound="b-siren-wail"]');
      await p.click('.apk-pop .apk-seg.pr .apk-sb:nth-child(3)');
      await p.click('.apk-pop .apk-seg.rp .apk-sb:nth-child(2)');
      await p.click('.apk-pop .apk-seg.rn .apk-sb:nth-child(2)');
      await p.evaluate(() => { const r = document.querySelector('.apk-pop .apk-range'); r.value = 70; r.dispatchEvent(new Event('input', {bubbles: true})); });
      const after = await p.evaluate(() => ({last: window.APK_PUT[window.APK_PUT.length - 1], txt: document.querySelector('#apk-test .apk-btn').textContent,
                                             parts: audDoParts(window.APK_PUT[window.APK_PUT.length - 1])}));
      ok(after.last === 'sound:b-siren-wail;v=70;p=2;r=n3' && /Siren wail/.test(after.txt) && /P2/.test(after.txt) && /3 times/.test(after.txt) && /70 %/.test(after.txt),
         V + 'choices change the line and the action (old form): ' + JSON.stringify(after));
      await p.click('.apk-pop .apk-own');
      const own = await p.evaluate(() => window.APK_PUT[window.APK_PUT.length - 1]);
      ok(own === 'sound:b-siren-wail;p=2;r=n3', V + 'the gateway\'s own volume: no v= in the action: ' + own);
      await p.keyboard.press('Escape');
      await wait(150);
      const closed = await p.evaluate(() => ({pop: !!document.querySelector('.apk-pop'), focus: document.activeElement && document.activeElement.classList.contains('apk-btn')}));
      ok(!closed.pop && closed.focus, V + 'Esc closes the popover, the focus back on the line: ' + JSON.stringify(closed));
      await p.evaluate(() => { const h = document.getElementById('apk-test'); if (h) h.remove(); });
    }
    // listening: the long poll, and leaving the tab stops it
    const lk = await p.$('#aud-strips .aud-strip[data-gw="' + cfg.gws[1] + '"] .aud-key');
    if (lk) await lk.click();
    await wait(2500);
    const lis = await p.evaluate(() => ({on: !!AUD.listen, lcd: (document.querySelector('#aud-strips .aud-strip[data-gw="' + AUD.gws[1].id + '"] .aud-lcd') || {}).textContent}));
    ok(lis.on && live.length >= 1 && /LISTENING HERE/.test(lis.lcd), V + 'listening live: ' + JSON.stringify(lis) + ' polls ' + live.length);
    const c2 = await clipped(p);
    ok(!c2.bad.length && !c2.wide, V + 'nothing cut or too wide (after use): ' + JSON.stringify(c2));
    if (vw[2] === 'phone') {
      // (5.93.3) the audio action's popover on a phone: inside the window, every pad reachable
      await p.evaluate(() => {
        const host = document.createElement('div');
        host.id = 'apk-test';
        host.style.cssText = 'position:fixed;left:8px;right:8px;top:90px;z-index:8000';
        const box = setValueBox(STATE.status, null, function () {});
        host.appendChild(box);
        document.body.appendChild(host);
        box.refresh('audio:*', 'sound:b-siren-wail;p=3;r=loop');
      });
      await p.click('#apk-test .apk-btn');
      await wait(300);
      const pp = await p.evaluate(() => {
        const q = document.querySelector('.apk-pop');
        if (!q) return null;
        const r = q.getBoundingClientRect(), vw = document.documentElement.clientWidth;
        return {left: r.left, right: r.right, vw, wide: document.documentElement.scrollWidth > vw + 1,
                btn: document.querySelector('#apk-test .apk-btn').getBoundingClientRect().right <= vw + 1};
      });
      ok(pp && pp.left >= 0 && pp.right <= pp.vw + 1 && !pp.wide && pp.btn, V + 'the rule sound popover fits a phone: ' + JSON.stringify(pp));
      if (shots) await shot(p, 'rule-audio-pop-phone.png');
      await p.keyboard.press('Escape');
      await p.evaluate(() => { const h = document.getElementById('apk-test'); if (h) h.remove(); });
      const ph = await p.evaluate(() => {
        const s = document.getElementById('aud-strips'), pads = document.getElementById('aud-pads');
        const cols = getComputedStyle(pads).gridTemplateColumns.split(' ').length;
        return {scroll: s.scrollWidth > s.clientWidth, cols};
      });
      ok(ph.scroll && ph.cols === 2, V + 'the strips scroll sideways, two pads a row: ' + JSON.stringify(ph));
      await p.evaluate(() => { document.getElementById('aud-strips').scrollLeft = 0; });
      await shot(p, 'phone-audio.png', true);
    } else await shot(p, 'desktop-audio-live.png', false);
    await p.click('.tabs button[data-tab="overview"]');
    await wait(400);
    const n0 = asked.length;
    await wait(AUD_WAIT());
    const after = asked.slice(n0).map(a => a[1]);
    ok(after.length === 0 && await p.evaluate(() => !AUD.listen), V + 'asked after the tab was left: ' + after.join(' '));
    ok(!errors.length, V + 'page errors: ' + errors.join(' | '));
    await ctx.close();
  }
  await b.close();
  console.log(JSON.stringify(out));
})().catch(async e => { out.bad.push('the script: ' + (e && e.stack || e)); try { if (b) await b.close(); } catch (x) {} console.log(JSON.stringify(out)); });
function AUD_WAIT() { return 4500; }
