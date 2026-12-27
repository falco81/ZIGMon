// The page half of test/review5932_audio_pi_strip.py: the Audio tab's strip of a Raspberry Pi gateway, in a stage the
// Python half set up (connected, dac, unheard), at a desktop's width and a phone's. Prints {bad, checked}.
const { chromium } = require('playwright');
const cfg = JSON.parse(process.env.H_CFG);
const shots = process.env.H_SHOTS || '';
const wait = (ms) => new Promise((r) => setTimeout(r, ms));
const out = { bad: [], checked: 0 };
const ok = (cond, what) => { out.checked++; if (!cond) out.bad.push(what); return cond; };
(async () => {
  const b = await chromium.launch();
  for (const [wd, ht, tag] of [[1440, 900, 'desktop'], [390, 844, 'phone']]) {
    const ctx = await b.newContext({ viewport: { width: wd, height: ht }, colorScheme: 'dark', deviceScaleFactor: shots ? 2 : 1 });
    const p = await ctx.newPage();
    const errors = [];
    p.on('pageerror', (e) => errors.push(String(e).slice(0, 300)));
    p.setDefaultTimeout(20000);
    await p.goto(cfg.base + '/', { waitUntil: 'domcontentloaded' });
    await p.evaluate(async () => fetch('?api=login', { method: 'POST', credentials: 'same-origin', headers: { 'Content-Type': 'application/json' },
      body: JSON.stringify({ name: 'owner', password: 'owner pass 12' }) }));
    await p.goto(cfg.base + '/index.php#audio', { waitUntil: 'domcontentloaded' });
    await p.waitForFunction(() => document.querySelectorAll('#aud-strips .aud-strip').length >= 1, null, { timeout: 20000 });
    const V = tag + ' ' + cfg.stage + ': ';
    const read = () => p.evaluate(() => {
      const s = document.querySelector('#aud-strips .aud-strip');
      const q = (sel) => { const e = s.querySelector(sel); return e ? e.textContent : ''; };
      return { text: s.textContent, peer: q('.aud-peer') || (s.querySelector('[class*=peer]') || {}).textContent || '', lcd: q('.aud-lcd'),
        badge: q('.aud-b'), bar: !!s.querySelector('.aud-lcd .bar'), led: (s.querySelector('.aud-led') || {}).className || '' };
    });
    if (cfg.stage === 'connected') {
      await p.waitForFunction(() => /Fake Pi speaker/.test(document.querySelector('#aud-strips .aud-strip').textContent), null, { timeout: 15000 }).catch(() => {});
      const r = await read();
      ok(/Fake Pi speaker/.test(r.text) && r.badge === 'Connected' && !/I2S/.test(r.text) && !/Wired/.test(r.text) && /BT speaker/.test(r.text),
        V + 'the speaker, connected, not I2S: ' + JSON.stringify(r));
    } else if (cfg.stage === 'dac') {
      await p.waitForFunction(() => /Pirate Audio headphones/.test(document.querySelector('#aud-strips .aud-strip').textContent), null, { timeout: 15000 }).catch(() => {});
      const r = await read();
      ok(/Pirate Audio headphones/.test(r.text) && r.badge === 'Headphones' && !/I2S/.test(r.text), V + 'the HAT\'s headphones: ' + JSON.stringify(r));
    } else {
      const got = await p.waitForFunction(() => /NOT PLAYING/.test((document.querySelector('#aud-strips .aud-strip .aud-lcd') || {}).textContent || ''),
        null, { timeout: 15000 }).then(() => true, () => false);
      await wait(800);
      const lit = await p.evaluate(() => typeof audLevelOf === 'function' && AUD.gws[0] ? audLevelOf(AUD.gws[0]) : -1);
      ok(lit === 0, V + 'no level drawn for a sound that does not play: ' + lit);
      const r = await read();
      ok(got && /SPEAKER IS NOT CONNECTED/.test(r.lcd) && !r.bar && r.badge === 'Not connected' && / y\b/.test(' ' + r.led.replace('aud-led', '')),
        V + 'said not playing, why, no progress bar: ' + JSON.stringify(r));
    }
    // (5.93.3) the cue's routing row says what the Pi plays to - its speaker by name, its HAT's headphones - not "wired"
    const route = await p.evaluate(() => { const r = document.querySelector('.aud-route'); return r ? r.textContent : ''; });
    ok(route && !/wired/.test(route) && (cfg.stage === 'dac' ? /Pirate Audio headphones/.test(route) : /Fake Pi speaker/.test(route))
       && (cfg.stage !== 'unheard' || /not connected/.test(route)), V + 'the routing row: ' + JSON.stringify(route));
    const over = await p.evaluate(() => document.documentElement.scrollWidth - window.innerWidth);
    ok(over <= 1, V + 'nothing wider than the window: ' + over);
    if (shots) await p.locator('#aud-strips .aud-strip').first().screenshot({ path: shots + '/strip-' + cfg.stage + '-' + tag + '.png' });
    ok(!errors.length, V + 'page errors: ' + errors.join(' | '));
    await ctx.close();
  }
  await b.close();
  console.log(JSON.stringify(out));
})().catch((e) => { out.bad.push('the script: ' + String(e).slice(0, 500)); console.log(JSON.stringify(out)); });
