// The page half of test/review595_core2_gwpage.py: the Core2's Screen module page on the gateway's own web page
// (esp32/tests/webmock.py "core2"), in the Pirate Audio HAT's style: ZIGMon's screens it got (rev, how many, taps), its
// pages as 320 x 240 thumbnails shown or hidden by their switch and reordered by the arrows, the "ZIGMon screens" switch
// that adds or drops "zigmon" from its pages; every change saved; the other settings in the plain form. A desktop and a
// phone. Prints {bad, checked}.
const { chromium } = require('playwright');
const fs = require('fs');
const cfg = JSON.parse(process.env.H_CFG);
const out = {bad: [], checked: 0};
const ok = (cond, what) => { out.checked++; if (!cond) out.bad.push(what); return cond; };
const wait = (ms) => new Promise((r) => setTimeout(r, ms));
fs.mkdirSync(cfg.shots, {recursive: true});
const look = () => ({
  scr: [...document.querySelectorAll('.pa-set .pa-scr')].map((t) => t.dataset.kind + (t.classList.contains('on') ? '+' : '-')),
  shots: [...document.querySelectorAll('.pa-set .pa-scr canvas')].map((c) => [c.width, c.height]),
  zsw: (document.querySelector('.pa-set input[data-key="zigmon_on"]') || {}).checked,
  status: (document.querySelector('.c2-scrs') || {}).innerText || '', card: [...document.querySelectorAll('.card h2')].map((x) => x.innerText).join(' | '),
  saved: (document.querySelector('.pa-saved') || {}).textContent || '',
  form: [...document.querySelectorAll('.pa-set form [name], .pa-set form input, .pa-set form select')].map((i) => i.name || i.dataset.key || i.type),
  wide: document.documentElement.scrollWidth > window.innerWidth + 1,
  // (screen 1.4.0) the screen lock's card
  lock: (() => {
    const c = document.querySelector('.pa-set .c2-lock');
    if (!c) return null;
    const sw = c.querySelector('input[data-key="pin_lock"]'), rm = c.querySelector('button[data-act="pin_remove"]');
    return {text: c.innerText, badge: ((c.querySelector('h2 .badge') || {}).textContent) || '', sw: sw ? sw.checked : null,
            swOff: sw ? sw.disabled : null, rmOff: rm ? rm.disabled : null, digits: /\b\d{4,8}\b/.test(c.innerText.replace(/\d+ s more/, ''))};
  })(),
  formPin: !!document.querySelector('.pa-set form [name="pin_lock"], .pa-set form input[data-key="pin_lock"]'),
});
(async () => {
  const b = await chromium.launch();
  for (const vw of [[1440, 1000, 'desktop'], [390, 844, 'phone']]) {
    const ctx = await b.newContext({viewport: {width: vw[0], height: vw[1]}, deviceScaleFactor: 2});
    const p = await ctx.newPage();
    const errors = [], saves = [];
    p.on('pageerror', (e) => errors.push(String(e).slice(0, 300)));
    const removes = [];
    p.on('request', (r) => { if (r.method() === 'POST' && /\/api\/m\/screen\/settings$/.test(r.url())) saves.push(JSON.parse(r.postData() || '{}')); });
    p.on('request', (r) => { if (r.method() === 'POST' && /\/api\/m\/screen\/x\/pin_remove$/.test(r.url())) removes.push(r.postData() || ''); });
    const previews = [];
    p.on('request', (r) => { if (r.method() === 'POST' && /\/api\/m\/screen\/x\/preview$/.test(r.url())) previews.push(JSON.parse(r.postData() || '{}')); });
    p.setDefaultTimeout(20000);
    const W = vw[2] + ': ';
    try {
      await p.goto(cfg.base + '/', {waitUntil: 'domcontentloaded'});
      await p.evaluate(() => { location.hash = '#/m/screen'; });
      await p.waitForSelector('.pa-set .pa-scr', {timeout: 20000});
      await p.waitForSelector('.c2-scrs', {timeout: 20000});
      // the page may be drawn twice while it loads: settled once both halves stay
      const settled = () => p.waitForFunction(() => document.querySelector('.c2-scrs') && document.querySelector('.pa-set .pa-scr') &&
        document.querySelector('.c2-batcard h2'), null, {timeout: 20000});
      await settled();
      await wait(700);
      await settled();
      let s = await p.evaluate(look);
      ok(s.scr.join(',') === 'home+,deck+,zigmon+,audio+,gateway+,battery+', W + 'six pages (1.4.0: battery), all shown, in order: ' + s.scr);
      ok(s.shots.length === 6 && s.shots.every((x) => x[0] === 160 && x[1] === 120), W + 'their pictures 320 x 240 (half): ' + JSON.stringify(s.shots));
      ok(s.zsw === true, W + 'the ZIGMon screens switch on');
      ok(/Living room/.test(s.status) && /Power/.test(s.status) && /From ZIGMon/.test(s.card), W + 'ZIGMon\'s screens it got: ' + s.status + ' / ' + s.card);
      ok(s.form.length === 0, W + '(1.4.0) every setting in its card, no plain form left: ' + JSON.stringify(s.form));
      ok(!s.wide, W + 'nothing wider than the window');
      await p.screenshot({path: cfg.shots + '/core2-' + vw[2] + '-screen.png', fullPage: true});
      // the ZIGMon screens off: "zigmon" dropped from the pages, saved
      await p.click('.pa-set label.switch:has(input[data-key="zigmon_on"])');
      await p.waitForFunction(() => /Saved/.test((document.querySelector('.pa-saved') || {}).textContent || ''), null, {timeout: 5000});
      s = await p.evaluate(look);
      ok(saves.length && saves[saves.length - 1].screens === 'home,deck,audio,gateway,battery', W + 'off: saved without zigmon: ' + JSON.stringify(saves));
      ok(s.scr.join(',') === 'home+,deck+,audio+,gateway+,battery+,zigmon-', W + 'its thumbnail hidden: ' + s.scr);
      // on again: back after the deck
      await p.click('.pa-set label.switch:has(input[data-key="zigmon_on"])');
      await p.waitForFunction((n) => (document.querySelector('.pa-saved') || {}).textContent === 'Saved', saves.length, {timeout: 5000});
      await wait(600);
      ok(saves[saves.length - 1].screens === 'home,deck,zigmon,audio,gateway,battery', W + 'on: back after the deck: ' + JSON.stringify(saves[saves.length - 1]));
      // a thumbnail's own switch and arrow: the gateway page hidden, the audio page moved earlier
      await p.click('.pa-set .pa-scr[data-kind="gateway"] label.pa-tg');
      await wait(700);
      await p.click('.pa-set .pa-scr[data-kind="audio"] .pa-mv:not(.pa-mv-r)');
      await wait(900);
      s = await p.evaluate(look);
      ok(saves[saves.length - 1].screens === 'home,deck,audio,zigmon,battery', W + 'hidden and moved, saved: ' + JSON.stringify(saves[saves.length - 1]));
      ok(s.zsw === true && s.scr.join(',') === 'home+,deck+,audio+,zigmon+,battery+,gateway-', W + 'drawn so: ' + s.scr);
      // (screen 1.4.0) the display settings as the Pi's page: sliders tried live while dragging and saved on release, the
      // night's two handles, Dim after, Off in silent mode, Next screen by itself, 0 / 180 degrees, the power button
      if (vw[2] === 'desktop') {
        const set = (key, v, ev) => p.evaluate(([k, x, e]) => { const r = document.querySelector('.pa-set input[data-key="' + k + '"]'); r.value = x; r.dispatchEvent(new Event(e, {bubbles: true})); }, [key, v, ev]);
        const lab = (key) => p.evaluate((k) => { const r = document.querySelector('.pa-set input[data-key="' + k + '"]'); const b = r && r.closest('.pa-slider'); return b ? b.querySelector('.pa-val').textContent : null; }, key);
        const cards = await p.evaluate(() => [...document.querySelectorAll('.pa-set .pa-card h2')].map((x) => x.firstChild && x.innerText.split('\n')[0]));
        ok(['Brightness', 'Orientation', 'Dimming and night', 'Screens', 'Screen lock'].every((c) => cards.includes(c)), W + 'the Pi\'s cards and the lock: ' + JSON.stringify(cards));
        const rng = await p.evaluate(() => ['brightness', 'dim_level', 'night_level', 'dark_after_s', 'rotate_s', 'night_from', 'night_to'].map((k) => { const r = document.querySelector('.pa-set input[data-key="' + k + '"]'); return r ? [k, r.type, r.min, r.max, r.value] : [k, null]; }));
        ok(rng.every((x) => x[1] === 'range'), W + 'every one a slider: ' + JSON.stringify(rng));
        ok(JSON.stringify(rng[0]) === '["brightness","range","1","100","60"]', W + 'In use 1..100 at 60: ' + JSON.stringify(rng[0]));
        ok(!(await p.$('.pa-set [data-key="deck_style"]')), W + 'no "Deck pages as" (the Core2\'s deck is ZIGMon\'s touch grid)');
        // In use: dragged, the display follows (previews), saved once let go
        let n = saves.length, pv = previews.length;
        for (const v of [55, 40, 25]) { await set('brightness', v, 'input'); await wait(120); }
        await set('brightness', 25, 'change');
        await wait(800);
        ok(previews.length > pv && previews.slice(pv).every((x) => 'brightness' in x) && previews[previews.length - 1].brightness === 25, W + 'In use tried live: ' + JSON.stringify(previews.slice(pv)));
        ok(saves.length === n + 1 && saves[n].brightness === 25, W + 'In use saved on release: ' + JSON.stringify(saves.slice(n)));
        ok((await lab('brightness')) === '25 %', W + 'its value shown');
        pv = previews.length;
        await set('night_level', 0, 'input');
        await wait(200);
        ok(previews.length > pv && previews[previews.length - 1].level === 0, W + 'At night tried as a level: ' + JSON.stringify(previews.slice(pv)));
        // Dim after: steps
        ok((await lab('dark_after_s')) === '1 min', W + 'Dim after 60 s: ' + (await lab('dark_after_s')));
        n = saves.length;
        await set('dark_after_s', 5, 'input');
        await set('dark_after_s', 5, 'change');
        await wait(800);
        ok((await lab('dark_after_s')) === '2 min' && saves.length === n + 1 && saves[n].dark_after_s === 120, W + 'Dim after 2 min saved: ' + JSON.stringify(saves.slice(n)));
        // the night: 22:00 -> 07:00 (9 h); a handle moved
        let night = await p.evaluate(() => (document.querySelector('.pa-night-l') || {}).textContent || '');
        ok(night.replace(/\s+/g, ' ') === '22:00 \u2192 07:00 (9 h)', W + 'the night: ' + night);
        n = saves.length;
        await set('night_from', 21, 'input');
        await set('night_from', 21, 'change');
        await wait(800);
        night = await p.evaluate(() => (document.querySelector('.pa-night-l') || {}).textContent || '');
        ok(night.replace(/\s+/g, ' ') === '21:00 \u2192 07:00 (10 h)' && saves[n] && saves[n].night_from === 21, W + 'night from 21 saved: ' + night + ' ' + JSON.stringify(saves.slice(n)));
        const nightCells = await p.evaluate(() => document.querySelectorAll('.pa-hours .pa-hr.n').length);
        ok(nightCells === 10, W + 'ten night hours drawn: ' + nightCells);
        // Off in silent mode, the power button, Next screen by itself
        n = saves.length;
        await p.click('.pa-set label.switch:has(input[data-key="off_in_silent"])');
        await wait(800);
        ok(saves[n] && saves[n].off_in_silent === false, W + 'Off in silent mode off saved: ' + JSON.stringify(saves.slice(n)));
        const pk = await p.evaluate(() => (document.querySelector('.pa-set input[data-key="power_key"]') || {}).checked);
        ok(pk === true, W + 'the power button switch, on');
        n = saves.length;
        await p.click('.pa-set label.switch:has(input[data-key="power_key"])');
        await wait(800);
        ok(saves[n] && saves[n].power_key === false, W + 'the power button switch off saved: ' + JSON.stringify(saves.slice(n)));
        ok((await lab('rotate_s')) === 'never', W + 'Next screen by itself: never');
        n = saves.length;
        await set('rotate_s', 2, 'input');
        await set('rotate_s', 2, 'change');
        await wait(800);
        ok(saves[n] && saves[n].rotate_s === 10 && (await lab('rotate_s')) === '10 s', W + 'Next screen every 10 s saved: ' + JSON.stringify(saves.slice(n)));
        // the touch vibration's strength: felt while dragging (preview {vibrate}), saved on release
        n = saves.length; pv = previews.length;
        await set('vib_strength', 80, 'input');
        await set('vib_strength', 80, 'change');
        await wait(800);
        ok(previews.slice(pv).some((x) => x.vibrate === 80) && saves[n] && saves[n].vib_strength === 80, W + 'the vibration strength tried and saved: ' + JSON.stringify(previews.slice(pv)) + JSON.stringify(saves.slice(n)));
        // the orientation: 0 and 180, tried and saved
        const rots = await p.evaluate(() => [...document.querySelectorAll('.pa-set .c2-rots .pa-rot')].map((b) => b.dataset.rot + (b.classList.contains('on') ? '+' : '')));
        ok(rots.join(',') === '0+,180', W + 'two orientations, 0 chosen: ' + rots);
        n = saves.length; pv = previews.length;
        await p.click('.pa-set .c2-rots .pa-rot[data-rot="180"]');
        await wait(800);
        ok(previews.slice(pv).some((x) => x.rotation === 180) && saves[n] && saves[n].rotation === '180', W + '180 tried and saved: ' + JSON.stringify(previews.slice(pv)) + JSON.stringify(saves.slice(n)));
        // the Battery card: the values the chip reads, the estimate, the chart
        const bt = await p.evaluate(() => { const c = document.querySelector('.c2-batcard'); return c ? {t: c.innerText, pts: (c.querySelector('canvas.c2-chart') || {dataset: {}}).dataset.points, w: (c.querySelector('.c2-gauge i') || {style: {}}).style.width} : null; });
        ok(bt && /72 %/.test(bt.t) && /Charging/.test(bt.t) && /4\.10 V/.test(bt.t) && /\+182 mA/.test(bt.t) && /745 mW/.test(bt.t), W + 'the Battery card\'s values: ' + JSON.stringify(bt));
        ok(bt && /5\.02 V\s+310 mA/.test(bt.t) && /41\.3 \u00b0C/.test(bt.t) && /\+12 mAh/.test(bt.t) && /System rail\s*4\.90 V/.test(bt.t) && /~1 h 20 min/.test(bt.t) && /estimate from the current/.test(bt.t) && /AXP192/.test(bt.t), W + 'USB, the chip, the estimate: ' + JSON.stringify(bt));
        ok(bt && bt.pts === '37' && bt.w === '72%', W + 'the chart\'s points and the gauge: ' + JSON.stringify(bt));
        await p.screenshot({path: cfg.shots + '/core2-' + vw[2] + '-display.png', fullPage: true});
        // back as they were for the phone
        await p.evaluate(() => fetch('/api/m/screen/settings', {method: 'POST', headers: {'Content-Type': 'application/json'}, credentials: 'same-origin',
          body: JSON.stringify({brightness: 60, dark_after_s: 60, night_from: 22, night_level: 10, off_in_silent: true, power_key: true, rotate_s: 0, rotation: '0'})}));
      }
      // (screen 1.4.0) the screen lock: shown, switched off and on, a forgotten PIN removed (the PIN itself never shown)
      if (vw[2] === 'desktop') {
        await p.waitForSelector('.pa-set .c2-lock input[data-key="pin_lock"]', {timeout: 10000});
        s = await p.evaluate(look);
        ok(s.lock && /Screen lock/.test(s.lock.text) && s.lock.badge === 'locked now', W + 'the lock card, locked now: ' + JSON.stringify(s.lock));
        ok(s.lock && s.lock.sw === true && s.lock.swOff === false && s.lock.rmOff === false, W + 'its switch on, Remove PIN offered: ' + JSON.stringify(s.lock));
        ok(s.lock && /set/.test(s.lock.text) && /Wrong tries in a row\s*2/.test(s.lock.text) && !s.lock.digits, W + 'PIN set, 2 wrong tries, no PIN shown: ' + JSON.stringify(s.lock));
        ok(!s.formPin, W + 'the switch not twice (not in the plain form too)');
        let n = saves.length;
        await p.click('.pa-set .c2-lock label.switch');
        await p.waitForFunction(() => /\boff\b/.test(((document.querySelector('.c2-lock h2 .badge') || {}).textContent) || ''), null, {timeout: 5000});
        ok(saves.length === n + 1 && saves[n].pin_lock === false && Object.keys(saves[n]).length === 1, W + 'off: posted pin_lock false: ' + JSON.stringify(saves.slice(n)));
        n = saves.length;
        await p.click('.pa-set .c2-lock label.switch');
        await p.waitForFunction(() => /locked now/.test(((document.querySelector('.c2-lock h2 .badge') || {}).textContent) || ''), null, {timeout: 5000});
        ok(saves.length === n + 1 && saves[n].pin_lock === true, W + 'on again: posted pin_lock true: ' + JSON.stringify(saves.slice(n)));
        // Remove PIN: asked first, cancelled = nothing posted
        await p.click('.pa-set .c2-lock button[data-act="pin_remove"]');
        await p.waitForSelector('#sheet .actions button.danger', {timeout: 5000});
        await p.click('#sheet .actions button:not(.danger)');
        await wait(400);
        ok(removes.length === 0, W + 'cancelled: no removal posted');
        await p.click('.pa-set .c2-lock button[data-act="pin_remove"]');
        await p.waitForSelector('#sheet .actions button.danger', {timeout: 5000});
        await p.click('#sheet .actions button.danger');
        await p.waitForFunction(() => /not set/.test(((document.querySelector('.c2-lock') || {}).innerText) || ''), null, {timeout: 5000});
        s = await p.evaluate(look);
        ok(removes.length === 1, W + 'Remove PIN posted once: ' + removes.length);
        ok(s.lock && s.lock.badge === 'off' && s.lock.sw === false && s.lock.swOff === false && s.lock.rmOff === true,
          W + 'removed: off, the switch still usable, Remove PIN unavailable: ' + JSON.stringify(s.lock));
        ok(s.lock && /Switch it on to set a PIN/.test(s.lock.text), W + 'says how a PIN is set: ' + JSON.stringify(s.lock));
        // (1.16.1) the switch with no PIN: a dialog asks it twice; a mismatch is refused, the same twice sets it and the lock on
        const pinSets = [];
        p.on('request', (r) => { if (r.method() === 'POST' && /\/api\/m\/screen\/x\/pin_set$/.test(r.url())) pinSets.push(JSON.parse(r.postData() || '{}')); });
        await p.click('.pa-set .c2-lock label.switch');
        await p.waitForSelector('#sheet input[data-key="pin1"]', {timeout: 5000});
        await p.fill('#sheet input[data-key="pin1"]', '4821');
        await p.fill('#sheet input[data-key="pin2"]', '4822');
        await p.click('#sheet button[data-act="pin_save"]');
        await wait(400);
        ok(pinSets.length === 0 && /do not match/.test(await p.evaluate(() => document.querySelector('#sheet').innerText)), W + 'two different PINs: refused, nothing sent');
        await p.fill('#sheet input[data-key="pin2"]', '4821');
        await p.click('#sheet button[data-act="pin_save"]');
        await p.waitForFunction(() => /\bset\b/.test(((document.querySelector('.c2-lock') || {}).innerText) || '') && !/not set/.test(((document.querySelector('.c2-lock') || {}).innerText) || ''), null, {timeout: 5000});
        s = await p.evaluate(look);
        ok(pinSets.length === 1 && pinSets[0].pin === '4821', W + 'the PIN sent once: ' + pinSets.length);
        ok(s.lock && s.lock.sw === true && s.lock.rmOff === false, W + 'the PIN set: the lock on, Remove PIN offered: ' + JSON.stringify(s.lock));
        ok(!(await p.evaluate(() => (document.querySelector('#sheet input[data-key="pin1"]') || {}).value)), W + 'the dialog gone, no PIN left in a field');
        await p.screenshot({path: cfg.shots + '/core2-' + vw[2] + '-lock.png', fullPage: true});
      } else {
        await p.waitForSelector('.pa-set .c2-lock', {timeout: 10000});
        await wait(500);
        s = await p.evaluate(look);
        ok(s.lock && /only its salted hash/.test(s.lock.text) && s.lock.swOff === false && !s.wide, W + 'the lock card on a phone, the PIN set from the page: ' + JSON.stringify(s.lock));
      }
      // (screen 1.5.0) the IMU's switch: shown (the Core2 has one), off by default, saved when switched on
      if (vw[2] === 'desktop') {
        const imu = await p.evaluate(() => { const i = document.querySelector('.pa-set input[data-key="imu_wake"]'); const r = i && i.closest('.pa-row'); return i ? {on: i.checked, t: r ? r.innerText : ''} : null; });
        ok(imu && imu.on === false && /Pick up \/ shake wakes the display/.test(imu.t) && /MPU6886/.test(imu.t), W + 'the IMU switch, off, naming the chip: ' + JSON.stringify(imu));
        const n = saves.length;
        await p.click('.pa-set label.switch:has(input[data-key="imu_wake"])');
        await wait(800);
        ok(saves[n] && saves[n].imu_wake === true && Object.keys(saves[n]).length === 1, W + 'the IMU switch on saved: ' + JSON.stringify(saves.slice(n)));
        await p.evaluate(() => fetch('/api/m/screen/settings', {method: 'POST', headers: {'Content-Type': 'application/json'}, credentials: 'same-origin', body: JSON.stringify({imu_wake: false})}));
        // (screen 1.5.0) Save power while dark: on by default, switched off and saved; the Battery card says the CPU's clock
        const sp = await p.evaluate(() => (document.querySelector('.pa-set input[data-key="save_power"]') || {}).checked);
        ok(sp === true, W + 'Save power while dark: on');
        const n2 = saves.length;
        await p.click('.pa-set label.switch:has(input[data-key="save_power"])');
        await wait(800);
        ok(saves[n2] && saves[n2].save_power === false, W + 'Save power off saved: ' + JSON.stringify(saves.slice(n2)));
        await p.evaluate(() => fetch('/api/m/screen/settings', {method: 'POST', headers: {'Content-Type': 'application/json'}, credentials: 'same-origin', body: JSON.stringify({save_power: true})}));
        const cpu = await p.evaluate(() => (document.querySelector('.c2-batcard') || {}).innerText || '');
        ok(/CPU\s*240 MHz/.test(cpu) && /80 MHz while the display is dark/.test(cpu), W + 'the Battery card shows the CPU clock: ' + cpu.slice(0, 300));
      }
      // (audio 1.3.0) the Audio module's microSD card: its state, the files (the shared search box), Play, Rename,
      // Download, Delete, Upload, Record to the card, where ZIGMon's recordings go, Format only after FORMAT typed
      {
        const aposts = [];
        const onReq = (r) => { if (r.method() === 'POST' && /\/api\/(m\/audio\/|dl$)/.test(r.url())) aposts.push([r.url().replace(/.*\/api\//, ''), JSON.parse(r.postData() || '{}')]); };
        await p.evaluate(() => fetch('/api/m/audio/x/sd_reset', {method: 'POST', headers: {'Content-Type': 'application/json'}, credentials: 'same-origin', body: '{}'}));
        p.on('request', onReq);
        await p.evaluate(() => { location.hash = '#/m/audio'; });
        await p.waitForSelector('.au-sd .au-sd-file', {timeout: 20000});
        await wait(500);
        const sdLook = () => p.evaluate(() => {
          const c = document.querySelector('.au-sd');
          return c ? {badge: (c.querySelector('h2 .badge') || {}).textContent, text: c.innerText, files: [...c.querySelectorAll('.au-sd-file')].map((f) => f.dataset.path),
            to: [...c.querySelectorAll('.au-sd-to button')].map((b) => b.dataset.recto + (b.classList.contains('on') ? '+' : '')),
            qs: !!c.querySelector('.qs .qs-f'), wide: document.documentElement.scrollWidth > window.innerWidth + 1} : null;
        });
        let a = await sdLook();
        ok(a && a.badge === 'mounted' && /SDHC\/SDXC/.test(a.text) && /FAT32/.test(a.text) && /exFAT is not supported/.test(a.text), W + 'the card: mounted, SDHC, FAT32, no exFAT said: ' + JSON.stringify(a && a.text.slice(0, 400)));
        ok(a && a.files.length === 3 && a.files[0] === '/sounds/doorbell.wav' && a.files[2].startsWith('/rec/'), W + 'three files, sounds first: ' + JSON.stringify(a && a.files));
        ok(a && /0:02/.test(a.text) && /3:16/.test(a.text) && /MP3/.test(a.text), W + 'their lengths and kinds: ' + JSON.stringify(a && a.text));
        ok(a && a.qs && a.to.join(',') === 'zigmon+,sd,both' && !a.wide, W + 'the shared search box, recordings to ZIGMon: ' + JSON.stringify(a && a.to));
        if (vw[2] === 'desktop') {
          // the filter: the shared syntax (field:value)
          await p.fill('.au-sd .qs input', 'folder:rec');
          await wait(300);
          a = await sdLook();
          ok(a.files.length === 1 && a.files[0].startsWith('/rec/'), W + 'folder:rec leaves the recording: ' + JSON.stringify(a.files));
          await p.fill('.au-sd .qs input', 'kind:mp3 OR doorbell');
          await wait(300);
          a = await sdLook();
          ok(a.files.length === 2 && !a.files.some((f) => f.startsWith('/rec/')), W + 'kind:mp3 OR doorbell: ' + JSON.stringify(a.files));
          await p.fill('.au-sd .qs input', '');
          await wait(300);
          // Play
          let n = aposts.length;
          await p.click('.au-sd .au-sd-file[data-path="/sounds/doorbell.wav"] button[data-act="sd-play"]');
          await wait(700);
          ok(aposts.slice(n).some((x) => /sd_play$/.test(x[0]) && x[1].path === '/sounds/doorbell.wav'), W + 'Play posted the path: ' + JSON.stringify(aposts.slice(n)));
          // Recordings to: both
          n = aposts.length;
          await p.click('.au-sd .au-sd-to button[data-recto="both"]');
          await p.waitForFunction(() => !!document.querySelector('.au-sd .au-sd-to button[data-recto="both"].on'), null, {timeout: 5000});
          ok(aposts.slice(n).some((x) => /audio\/settings$/.test(x[0]) && x[1].record_to === 'both' && Object.keys(x[1]).length === 1), W + 'record_to both saved: ' + JSON.stringify(aposts.slice(n)));
          // Rename
          n = aposts.length;
          await p.click('.au-sd .au-sd-file[data-path="/sounds/doorbell.wav"] button[data-act="sd-rename"]');
          await p.waitForSelector('#sheet input[data-key="sd_name"]', {timeout: 5000});
          await p.fill('#sheet input[data-key="sd_name"]', 'front door.wav');
          await p.click('#sheet .actions button.primary');
          await p.waitForSelector('.au-sd .au-sd-file[data-path="/sounds/front door.wav"]', {timeout: 8000});
          ok(aposts.slice(n).some((x) => /sd_rename$/.test(x[0]) && x[1].name === 'front door.wav'), W + 'renamed: ' + JSON.stringify(aposts.slice(n)));
          // Download: the file picked, then the one-time link
          n = aposts.length;
          await p.click('.au-sd .au-sd-file[data-path="/sounds/front door.wav"] button[data-act="sd-download"]');
          await wait(900);
          const dl = aposts.slice(n);
          ok(dl.length >= 2 && /sd_pick$/.test(dl[0][0]) && dl[0][1].path === '/sounds/front door.wav' && dl[1][0] === 'dl' && dl[1][1].what === 'sdfile', W + 'download: picked, then /dl sdfile: ' + JSON.stringify(dl));
          // Delete: asked first
          n = aposts.length;
          await p.click('.au-sd .au-sd-file[data-path="/rec/rec-20261230-174502.wav"] button[data-act="sd-delete"]');
          await p.waitForSelector('#sheet .actions button.danger', {timeout: 5000});
          await p.click('#sheet .actions button:not(.danger)');
          await wait(400);
          ok(!aposts.slice(n).some((x) => /sd_delete$/.test(x[0])), W + 'delete cancelled: nothing posted');
          await p.click('.au-sd .au-sd-file[data-path="/rec/rec-20261230-174502.wav"] button[data-act="sd-delete"]');
          await p.waitForSelector('#sheet .actions button.danger', {timeout: 5000});
          await p.click('#sheet .actions button.danger');
          await p.waitForFunction(() => !document.querySelector('.au-sd .au-sd-file[data-path="/rec/rec-20261230-174502.wav"]'), null, {timeout: 8000});
          ok(aposts.slice(n).some((x) => /sd_delete$/.test(x[0]) && x[1].path === '/rec/rec-20261230-174502.wav'), W + 'deleted after the question');
          // Upload: a 10 000-byte WAV in three pieces of at most 4 KB
          n = aposts.length;
          const wav = Buffer.alloc(10000);
          wav.write('RIFF', 0);
          await p.setInputFiles('.au-sd input[type=file]', {name: 'chime 2.wav', mimeType: 'audio/wav', buffer: wav});
          await p.waitForSelector('.au-sd .au-sd-file[data-path="/sounds/chime 2.wav"]', {timeout: 10000});
          const ups = aposts.slice(n).filter((x) => /sd_upload$/.test(x[0]));
          ok(ups.length === 3 && ups[0][1].offset === 0 && ups[0][1].name === 'chime 2.wav' && ups[1][1].offset === 4096 && ups[2][1].offset === 8192 &&
            ups.every((x) => x[1].total === 10000 && x[1].data.length <= 5464), W + 'uploaded in 3 pieces: ' + JSON.stringify(ups.map((x) => [x[1].offset, x[1].data.length])));
          // Record to the card
          n = aposts.length;
          await p.fill('.au-sd input[aria-label="Seconds to record"]', '20');
          await p.click('.au-sd button[data-act="sd-record"]');
          await wait(800);
          ok(aposts.slice(n).some((x) => /sd_record$/.test(x[0]) && x[1].seconds === 20), W + 'Record to the card, 20 s: ' + JSON.stringify(aposts.slice(n)));
          // Format: the button stays off until FORMAT is typed exactly
          n = aposts.length;
          await p.click('.au-sd button[data-act="sd-format"]');
          await p.waitForSelector('#sheet input[data-key="sd_confirm"]', {timeout: 5000});
          const dis = async () => p.evaluate(() => document.querySelector('#sheet button[data-act="sd-format-go"]').disabled);
          ok(await dis(), W + 'Format off before anything is typed');
          await p.fill('#sheet input[data-key="sd_confirm"]', 'format');
          ok(await dis(), W + 'Format still off for "format"');
          const said = await p.evaluate(() => document.querySelector('#sheet').innerText);
          ok(/Every file on the card is erased/.test(said) && /FAT32/.test(said), W + 'the sheet says what it does: ' + said.slice(0, 200));
          await p.fill('#sheet input[data-key="sd_confirm"]', 'FORMAT');
          ok(!(await dis()), W + 'Format on once FORMAT is typed');
          await p.click('#sheet button[data-act="sd-format-go"]');
          await p.waitForFunction(() => /formatting/.test(((document.querySelector('.au-sd h2 .badge') || {}).textContent) || ''), null, {timeout: 5000});
          ok(aposts.slice(n).filter((x) => /sd_format$/.test(x[0])).length === 1 && aposts.slice(n).find((x) => /sd_format$/.test(x[0]))[1].confirm === 'FORMAT', W + 'sd_format posted once with FORMAT');
          await p.waitForFunction(() => /mounted/.test(((document.querySelector('.au-sd h2 .badge') || {}).textContent) || '') && !document.querySelector('.au-sd .au-sd-file') &&
            /No sounds on the card yet/.test((document.querySelector('.au-sd') || {}).innerText || ''), null, {timeout: 10000}).catch(() => {});
          a = await sdLook();
          ok(/No sounds on the card yet/.test(a.text), W + 'formatted: empty, mounted again: ' + JSON.stringify(a.text.slice(0, 300)));
          await p.screenshot({path: cfg.shots + '/core2-' + vw[2] + '-microsd.png', fullPage: true});
        } else {
          await p.screenshot({path: cfg.shots + '/core2-' + vw[2] + '-microsd.png', fullPage: true});
        }
        p.off('request', onReq);
        await p.evaluate(() => { location.hash = '#/m/screen'; });
      }
      // back as it was for the next viewport
      await p.evaluate(() => fetch('/api/m/screen/settings', {method: 'POST', headers: {'Content-Type': 'application/json'}, credentials: 'same-origin',
        body: JSON.stringify({screens: 'home,deck,zigmon,audio,gateway,battery'})}));
      ok(!errors.length, W + 'no page errors: ' + JSON.stringify(errors));
    } catch (e) {
      try { await p.screenshot({path: cfg.shots + '/core2-' + vw[2] + '-fail.png'}); } catch (e2) { /* */ }
      out.bad.push(W + String(e).slice(0, 400) + (errors.length ? ' - page errors: ' + JSON.stringify(errors) : ''));
    }
    await ctx.close();
  }
  await b.close();
  console.log(JSON.stringify(out));
})();
