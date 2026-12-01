// The page half of test/review5633_zigbee_channel.py: Settings > Devices > Zigbee, the "Zigbee channel advisor" card -
// off, on (change / keep / the channel unknown with its picker / nothing to go on) - at a desktop's width and a phone's,
// with screenshots into cfg.shots. The Python side sets each state when asked through cfg.ctl. Prints {bad, said, checked}.
const { chromium } = require('playwright');
const fs = require('fs');
const cfg = JSON.parse(process.env.H_CFG);
const out = {bad: [], said: [], checked: 0};
const ok = (cond, what) => { out.checked++; if (!cond) out.bad.push(what); return cond; };
const wait = (ms) => new Promise((r) => setTimeout(r, ms));
fs.mkdirSync(cfg.shots, {recursive: true});

async function want(state) {
  try { fs.unlinkSync(cfg.ack); } catch (e) { /* none */ }
  fs.writeFileSync(cfg.ctl, state);
  for (let i = 0; i < 100; i++) {
    if (fs.existsSync(cfg.ack) && fs.readFileSync(cfg.ack, 'utf8') === state) return;
    await wait(50);
  }
  out.bad.push('the state ' + state + ' was not set');
}

const card = () => {
  const c = document.getElementById('zbch-card');
  const q = (s) => c.querySelector(s);
  const t = (s) => ((q(s) || {}).textContent || '').replace(/\s+/g, ' ').trim();
  const box = c.getBoundingClientRect();
  // anything drawn outside the card, or text cut where it should not be
  const outside = Array.from(c.querySelectorAll('.zbch-plot *, .zbch-verdict *, .zbch-r *')).filter((e) => {
    const r = e.getBoundingClientRect();
    return r.width && (r.left < box.left - 1 || r.right > box.right + 1);
  }).map((e) => e.className || e.tagName).slice(0, 5);
  return {shown: c.offsetParent !== null, off: !!q('.zbch-off'), verdict: (q('.zbch-verdict') || {}).className || '',
    big: t('.zbch-big b'), sum: t('.zbch-sum'), cur: t('.zbch-cur'), pick: !!q('select.zbch-pick'),
    aps: Array.from(c.querySelectorAll('.zbch-ap')).map((e) => e.textContent), cols: c.querySelectorAll('.zbch-col').length,
    best: Array.from(c.querySelectorAll('.zbch-col.best')).length, curCol: Array.from(c.querySelectorAll('.zbch-col.cur')).length,
    rank: Array.from(c.querySelectorAll('.zbch-r')).map((e) => e.textContent.replace(/\s+/g, ' ').trim()),
    caution: t('.zbch-caution'), foot: t('.zbch-foot'), outside,
    wide: document.documentElement.scrollWidth > innerWidth + 1};
};

(async () => {
  const b = await chromium.launch();
  try {
    for (const vw of [[1440, 1100, 'desktop'], [390, 1400, 'phone']]) {
      const ctx = await b.newContext({viewport: {width: vw[0], height: vw[1]}, colorScheme: 'dark', deviceScaleFactor: vw[2] === 'phone' ? 2 : 1});
      const p = await ctx.newPage();
      const errors = [];
      p.on('pageerror', (e) => errors.push(String(e).slice(0, 300)));
      p.setDefaultTimeout(30000);
      const W = vw[2] + ': ';
      await want('off');
      await want('change');
      await p.goto(cfg.base + '/');
      await p.evaluate(async () => fetch('?api=login', {method: 'POST', credentials: 'same-origin',
        headers: {'Content-Type': 'application/json'}, body: JSON.stringify({name: 'owner', password: 'owner pass 12'})}));
      await p.goto(cfg.base + '/');
      await p.waitForFunction(() => window.STATE && STATE.status, null, {timeout: 20000});
      await p.evaluate(() => { showTab('control'); showControlSection('dev-zigbee'); });
      await p.waitForSelector('#zbch-card .zbch-off', {timeout: 20000});
      await p.evaluate(() => Array.from(document.querySelectorAll('body *')).forEach((x) => {
        const c = getComputedStyle(x).position;
        if ((c === 'sticky' || c === 'fixed') && !x.closest('#zmodal') && x.id !== 'toast') x.style.position = 'static';
      }));
      let c = await p.evaluate(card);
      ok(c.shown && c.off && !c.verdict, W + 'off: ' + JSON.stringify(c).slice(0, 300));
      const setting = await p.evaluate(() => !!document.querySelector('#set-host-dev-zigbee [data-k="zigbee_channel_advisor"]'));
      ok(setting, W + 'the switch is in the Zigbee section\'s Settings');
      await (await p.$('#zbch-card')).screenshot({path: cfg.shots + '/zigmon-advisor-off-' + vw[2] + '.png'});

      const show = async (state, name) => {
        await want(state);
        await p.evaluate(() => { ZBCH.d = null; loadZbch(true); });
        await p.waitForSelector('#zbch-card .zbch-verdict', {timeout: 20000});
        await wait(300);
        const r = await p.evaluate(card);
        await (await p.$('#zbch-card')).screenshot({path: cfg.shots + '/zigmon-advisor-' + name + '-' + vw[2] + '.png'});
        return r;
      };
      await want('on');
      c = await show('change', 'change');
      ok(/\bwarn\b/.test(c.verdict) && c.big === '25' && /^Channel 25 would be clearly better than 11/.test(c.sum), W + 'change: ' + c.big + ' ' + c.sum);
      ok(/uses channel 11 \(Zigbee2MQTT\)/.test(c.cur) && !c.pick, W + 'change: the channel from Zigbee2MQTT: ' + c.cur);
      ok(c.cols === 16 && c.best === 1 && c.curCol === 1, W + 'change: the columns: ' + [c.cols, c.best, c.curCol]);
      ok(c.aps.length === 3 && c.aps.some((x) => /Attic AP · 6 · 40/.test(x)), W + 'change: the access points: ' + JSON.stringify(c.aps));
      ok(c.rank.length === 3 && /^1\s*Channel 25/.test(c.rank[0]) && /3 dB quieter than channel 11/.test(c.rank[0]) && /away from your access points on Wi-Fi 1, 6, 11/.test(c.rank[0]),
        W + 'change: the ranking: ' + JSON.stringify(c.rank));
      ok(c.rank.some((x) => /Channel 26/.test(x) && /lower TX power on some devices/.test(x)) || !c.rank.some((x) => /Channel 26/.test(x)), W + 'change: 26 marked');
      ok(/^Advice only\. Changing the Zigbee channel is done in Zigbee2MQTT/.test(c.caution) && /paired again/.test(c.caution), W + 'change: the caution: ' + c.caution);
      ok(/Noise measured by Hall gateway \(EFR32\) · 3 Wi-Fi radios from UniFi/.test(c.foot), W + 'change: the sources: ' + c.foot);
      ok(!c.outside.length && !c.wide, W + 'change: nothing outside: ' + JSON.stringify(c.outside) + ' wide ' + c.wide);
      // every channel, unfolded
      await p.evaluate(() => { document.querySelector('#zbch-card details.zbch-all').open = true; });
      await (await p.$('#zbch-card')).screenshot({path: cfg.shots + '/zigmon-advisor-all-' + vw[2] + '.png'});
      const rows = await p.evaluate(() => document.querySelectorAll('#zbch-card .zbch-tbl tbody tr').length);
      ok(rows === 16, W + 'all 16 channels: ' + rows);

      c = await show('keep', 'keep');
      ok(/\bok\b/.test(c.verdict) && c.sum === 'Channel 25 is the best here. Keep it.', W + 'keep: ' + c.sum);

      c = await show('unknown', 'unknown');
      ok(/\binfo\b/.test(c.verdict) && c.pick && /Which channel does your Zigbee network use\?/.test(c.sum), W + 'unknown: the picker: ' + c.sum);
      await p.selectOption('#zbch-card select.zbch-pick', '11');
      await p.waitForFunction(() => ZBCH.d && ZBCH.d.current === 11, null, {timeout: 20000});
      await wait(300);
      c = await p.evaluate(card);
      ok(/\bwarn\b/.test(c.verdict) && c.pick && c.curCol === 1, W + 'unknown: picked 11, compared: ' + c.sum);
      await (await p.$('#zbch-card')).screenshot({path: cfg.shots + '/zigmon-advisor-picked-' + vw[2] + '.png'});
      await p.selectOption('#zbch-card select.zbch-pick', '');
      await p.waitForFunction(() => ZBCH.d && ZBCH.d.current === null, null, {timeout: 20000});
      ok(!c.wide, W + 'unknown: nothing wider than the window');
      ok(!errors.length, W + 'page errors: ' + errors.join(' | '));
      await ctx.close();
      if (vw[2] === 'desktop') await want('change');
    }
    // nothing to go on (last: it takes the noise and the access points away)
    const ctx = await b.newContext({viewport: {width: 1440, height: 1000}, colorScheme: 'dark'});
    const p = await ctx.newPage();
    await want('nodata');
    await p.goto(cfg.base + '/');
    await p.evaluate(async () => fetch('?api=login', {method: 'POST', credentials: 'same-origin',
      headers: {'Content-Type': 'application/json'}, body: JSON.stringify({name: 'owner', password: 'owner pass 12'})}));
    await p.goto(cfg.base + '/');
    await p.waitForFunction(() => window.STATE && STATE.status, null, {timeout: 20000});
    await p.evaluate(() => { showTab('control'); showControlSection('dev-zigbee'); });
    await p.waitForSelector('#zbch-card .zbch-verdict', {timeout: 20000});
    await wait(1500);
    await p.evaluate(() => { ZBCH.d = null; loadZbch(true); });
    await wait(1500);
    const c = await p.evaluate(card);
    ok(/\bdim\b/.test(c.verdict) && /Nothing to go on yet/.test(c.sum) && c.cols === 0, 'nodata: ' + c.sum + ' cols ' + c.cols);
    await (await p.$('#zbch-card')).screenshot({path: cfg.shots + '/zigmon-advisor-nodata-desktop.png'});
    await ctx.close();
  } catch (e) {
    out.bad.push('the run: ' + String(e).slice(0, 600));
  } finally {
    await b.close();
  }
  console.log(JSON.stringify(out));
})();
