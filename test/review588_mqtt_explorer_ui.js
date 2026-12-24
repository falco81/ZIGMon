// The page half of test/review588_mqtt_explorer_ui.py: the MQTT tab at a desktop's width and a phone's, in one of
// the stages the Python half set up (off, viewer, on). Prints one JSON line: {bad: [...], said: [...], checked: n}.
const { chromium } = require('playwright');
const cfg = JSON.parse(process.env.H_CFG);
const shots = process.env.H_SHOTS || '';
const wait = ms => new Promise(r => setTimeout(r, ms));
const out = {bad: [], said: [], checked: 0};
const ok = (cond, what) => { out.checked++; if (!cond) out.bad.push(what); return cond; };
const shot = async (p, name, loc) => {
  if (!shots) return;
  try { await (loc || p).screenshot({path: shots + '/' + name, fullPage: !loc && /^phone-(list|tree)/.test(name)}); out.said.push('shot ' + name); }
  catch (e) { out.said.push('no shot ' + name + ': ' + e); }
};
let b = null;
(async () => {
  b = await chromium.launch();
  const sizes = cfg.stage === 'viewer' ? [[1440, 900, 'desktop']] : [[1440, 900, 'desktop'], [390, 844, 'phone']];
  for (const vw of sizes) {
    const ctx = await b.newContext({viewport: {width: vw[0], height: vw[1]}, colorScheme: 'dark', deviceScaleFactor: 2,
                                    timezoneId: 'Europe/Prague'});
    const p = await ctx.newPage();
    const errors = [];
    const asked = [];
    p.on('pageerror', e => errors.push(String(e).slice(0, 300)));
    p.on('request', r => { if (/[?&]api=mqtt-explorer(&|$)/.test(r.url())) asked.push(Date.now()); });
    p.setDefaultTimeout(15000);
    await p.goto(cfg.base + '/');
    const who = cfg.stage === 'viewer' ? {name: 'vera', password: 'vera pass 1234'} : {name: 'owner', password: 'owner pass 12'};
    await p.evaluate(async w => fetch('?api=login', {method: 'POST', credentials: 'same-origin',
      headers: {'Content-Type': 'application/json'}, body: JSON.stringify(w)}), who);
    await p.goto(cfg.base + '/');
    await p.waitForFunction(() => window.STATE && STATE.status, null, {timeout: 20000});
    await wait(400);
    const V = vw[2] + ' ' + cfg.stage + ': ';
    const tabs = await p.evaluate(() => Array.from(document.querySelectorAll('.tabs button[data-tab]'))
      .filter(x => !x.hidden).map(x => x.dataset.tab));
    if (cfg.stage === 'off' || cfg.stage === 'viewer') {
      ok(tabs.indexOf('mqtt') < 0 && tabs.indexOf('approvals') >= 0, V + 'no MQTT tab: ' + tabs.join(','));
      // asked for by its address all the same: it says why, and asks nothing
      await p.goto(cfg.base + '/index.php#mqtt');
      await p.waitForFunction(() => window.STATE && STATE.status && STATE.tab === 'mqtt', null, {timeout: 20000});
      await wait(2500);
      const st = await p.evaluate(() => ({off: !document.getElementById('mqx-offstate').hidden,
        main: !document.getElementById('mqx-main').hidden || getComputedStyle(document.getElementById('mqx-card')).display !== 'none',
        text: document.getElementById('mqx-offstate').textContent,
        btn: !!document.getElementById('mqx-switch-on')}));
      ok(st.off && !st.main, V + 'the off state is shown: ' + JSON.stringify(st).slice(0, 200));
      if (cfg.stage === 'off') ok(/The MQTT tab is off/.test(st.text) && /30 s/.test(st.text) && st.btn, V + 'it says it is off and offers to switch it on');
      else ok(/for an administrator/.test(st.text) && !st.btn, V + 'a viewer is told it is an administrator\'s');
      ok(asked.length === 0, V + 'asked the daemon ' + asked.length + ' times');
      if (cfg.stage === 'off') {
        // the setting is there, on Diagnostics
        const set = await p.evaluate(() => { showTab('control'); showControlSection('sys-diag');
          return new Promise(r => setTimeout(() => { const k = document.querySelector('[data-k="mqtt_explorer"]');
            r({found: !!k, on: k ? !!k.checked : null, sec: k ? (k.closest('[data-sec]') || {}).dataset.sec : ''}); }, 600)); });
        ok(set.found && set.on === false && set.sec === 'sys-diag', V + 'the switch on Diagnostics: ' + JSON.stringify(set));
        if (vw[2] === 'desktop') {
          await p.evaluate(() => showTab('mqtt'));
          await wait(300);
          await shot(p, 'desktop-off.png');
        }
      }
      ok(!errors.length, V + 'page errors: ' + errors.join(' | '));
      await ctx.close();
      continue;
    }
    // ---- on --------------------------------------------------------------------------------------------------
    const at = tabs.indexOf('mqtt');
    ok(at > 0 && tabs[at - 1] === 'approvals', V + 'the MQTT tab right after Public API: ' + tabs.join(','));
    await wait(2000);
    ok(asked.length === 0, V + 'asked while the Overview was shown: ' + asked.length);
    await p.click('.tabs button[data-tab="mqtt"]');
    await p.waitForFunction(() => document.querySelectorAll('#mqx-list .mqx-row').length >= 12, null, {timeout: 15000});
    await wait(1200);
    const head = await p.evaluate(() => ({pill: document.getElementById('mqx-pill').className,
      text: document.getElementById('mqx-pill-text').textContent, topics: +document.getElementById('mqx-s-topics').textContent,
      rate: document.getElementById('mqx-s-rate').textContent, hash: location.hash}));
    ok(/\bok\b/.test(head.pill) && /^Connected to 127\.0\.0\.1:\d+/.test(head.text) && head.topics >= 12 && head.hash === '#mqtt',
       V + 'the strip: ' + JSON.stringify(head));
    const row = async topic => p.evaluate(t => {
      const r = Array.from(document.querySelectorAll('#mqx-list .mqx-row')).find(x => x._topic === t);
      if (!r) return null;
      return {topic: r.querySelector('.mqx-t').textContent, n: (r.querySelector('.mqx-n') || {}).textContent,
              R: !!r.querySelector('.mqx-r'), J: !!r.querySelector('.mqx-j'), p: r.querySelector('.mqx-p').textContent,
              on: Array.from(r.querySelectorAll('.mqx-p .mqx-on')).map(x => x.textContent),
              off: Array.from(r.querySelectorAll('.mqx-p .mqx-off')).map(x => x.textContent),
              num: Array.from(r.querySelectorAll('.mqx-p .mqx-num')).map(x => x.textContent),
              bin: !!r.querySelector('.mqx-p .mqx-bin'), age: r.querySelector('.mqx-age').textContent};
    }, topic);
    const lamp = await row('zigbee2mqtt/Fake lamp');
    ok(lamp && lamp.topic === 'zigbee2mqtt/Fake lamp' && lamp.n === '1' && lamp.R && lamp.J
       && /state: ON/.test(lamp.p) && lamp.on.indexOf('ON') >= 0 && lamp.num.indexOf('180') >= 0, V + 'a retained JSON row: ' + JSON.stringify(lamp));
    const door = await row('zigbee2mqtt/Fake door');
    ok(door && door.off.indexOf('false') >= 0, V + 'false in red: ' + JSON.stringify(door));
    const lwt = await row('tele/fakesonoff/LWT');
    ok(lwt && lwt.off.indexOf('Offline') >= 0 && lwt.R, V + 'Offline in red: ' + JSON.stringify(lwt));
    const online = await row('shellies/fakeplug-01/online');
    ok(online && online.on.indexOf('true') >= 0, V + 'true in green: ' + JSON.stringify(online));
    const snap = await row('fakehome/camera/snapshot');
    ok(snap && snap.bin && /binary · 250 B/.test(snap.p) && /00 01 02/.test(snap.p), V + 'binary as hex: ' + JSON.stringify(snap));
    const live = await row('zigbee2mqtt/Fake climate');
    ok(live && +live.n >= 2 && !live.R && /temperature: 21/.test(live.p), V + 'a live topic counting: ' + JSON.stringify(live));
    // a row that changes glows
    const glow = await p.evaluate(() => new Promise(res => {
      const seen = new Set();
      const ob = new MutationObserver(ms => ms.forEach(m => { if (m.target.classList && m.target.classList.contains('hot')) seen.add(m.target._topic); }));
      ob.observe(document.getElementById('mqx-list'), {attributes: true, subtree: true, attributeFilter: ['class']});
      setTimeout(() => { ob.disconnect(); res(Array.from(seen)); }, 3500);
    }));
    ok(glow.indexOf('zigbee2mqtt/Fake climate') >= 0 && glow.indexOf('zigbee2mqtt/Fake lamp') < 0, V + 'what glowed: ' + glow.join(','));
    if (vw[2] === 'desktop') {
      await p.evaluate(() => document.getElementById('mqx-q').blur());
      await shot(p, 'desktop-list.png');
    } else {
      await shot(p, 'phone-list.png');
    }
    // the geometry
    const geo = await p.evaluate(() => ({doc: document.documentElement.scrollWidth, win: window.innerWidth,
      over: Array.from(document.querySelectorAll('#tab-mqtt *')).filter(x => { const r = x.getBoundingClientRect();
        return r.width && r.right > window.innerWidth + 1 && !x.closest('.mqx-p') && !x.closest('.mqx-t'); })
        .map(x => x.id || x.className || x.tagName).slice(0, 6)}));
    ok(geo.doc <= geo.win + 1 && !geo.over.length, V + 'wider than the window: ' + JSON.stringify(geo));
    // the search: through payloads, then topics, then a regular expression
    const shown = () => p.evaluate(() => Array.from(document.querySelectorAll('#mqx-list .mqx-row')).map(x => x._topic));
    await p.fill('#mqx-q', 'garage door closes');
    await wait(250);
    let s1 = await shown();
    ok(s1.length === 1 && s1[0] === 'fakehome/garage/note', V + 'found by its payload: ' + s1.join(','));
    ok(await p.evaluate(() => document.querySelectorAll('#mqx-list mark').length >= 2), V + 'the words found are marked');
    ok(/^1 of \d+$/.test(await p.textContent('#mqx-found')), V + 'the count: ' + await p.textContent('#mqx-found'));
    await p.fill('#mqx-q', 'fake device 17');
    await wait(250);
    s1 = await shown();
    ok(s1.length === 1 && s1[0] === 'zigbee2mqtt/bridge/devices', V + 'found deep in a JSON list: ' + s1.join(','));
    await p.fill('#mqx-q', 'FAKEPLUG relay');
    await wait(250);
    s1 = await shown();
    ok(s1.length === 2 && s1.every(t => t.indexOf('shellies/fakeplug-01/relay/0') === 0), V + 'by topic, any case, every word: ' + s1.join(','));
    await p.click('#mqx-re');
    await p.fill('#mqx-q', '^shellies/.*/(online|power)$');
    await wait(250);
    s1 = await shown();
    ok(s1.length === 2, V + 'a regular expression: ' + s1.join(','));
    await p.fill('#mqx-q', '([');
    await wait(250);
    ok(await p.evaluate(() => document.getElementById('mqx-findbox').classList.contains('bad')
       && /not valid/.test(document.getElementById('mqx-nothing').textContent)), V + 'a bad regular expression is said');
    await p.click('#mqx-re');
    await p.fill('#mqx-q', '');
    await wait(250);
    // the chips
    await p.click('#mqx-chips button[data-chip="json"]');
    await wait(200);
    s1 = await shown();
    ok(s1.length >= 5 && s1.indexOf('tele/fakesonoff/LWT') < 0 && s1.indexOf('zigbee2mqtt/bridge/devices') >= 0, V + 'JSON only: ' + s1.join(','));
    await p.click('#mqx-chips button[data-chip="retained"]');
    await wait(200);
    s1 = await shown();
    ok(s1.indexOf('zigbee2mqtt/Fake climate') < 0 && s1.indexOf('tele/fakesonoff/LWT') >= 0, V + 'retained only: ' + s1.join(','));
    await p.click('#mqx-chips button[data-chip="recent"]');
    await wait(200);
    s1 = await shown();
    ok(s1.indexOf('zigbee2mqtt/Fake climate') >= 0, V + 'changed recently: ' + s1.join(','));
    await p.click('#mqx-chips button[data-chip="all"]');
    // the sort
    await p.selectOption('#mqx-sort', 'count');
    await wait(200);
    s1 = await shown();
    ok(['zigbee2mqtt/Fake climate', 'shellies/fakeplug-01/relay/0/power'].indexOf(s1[0]) >= 0, V + 'most messages first: ' + s1.slice(0, 3).join(','));
    await p.selectOption('#mqx-sort', 'topic');
    await wait(200);
    s1 = await shown();
    ok(s1.join('\n') === s1.slice().sort().join('\n'), V + 'A-Z');
    // the drawer
    await p.click('#mqx-list .mqx-row >> text=Fake lamp');
    await p.waitForFunction(() => MQX.detail && MQX.detail.topic === 'zigbee2mqtt/Fake lamp');
    await wait(200);
    const dr = await p.evaluate(() => ({open: !document.getElementById('mqx-drawer').hidden,
      topic: document.getElementById('mqx-dtopic').textContent,
      facts: Array.from(document.querySelectorAll('#mqx-dbody .mqx-fact')).map(x => x.textContent),
      code: (document.querySelector('#mqx-dbody .mqx-code') || {}).textContent || '',
      keys: document.querySelectorAll('#mqx-dbody .mqx-code .mqx-k').length,
      on: Array.from(document.querySelectorAll('#mqx-dbody .mqx-code .mqx-on')).map(x => x.textContent),
      nums: document.querySelectorAll('#mqx-dbody .mqx-code .mqx-num').length,
      w: document.getElementById('mqx-drawer').getBoundingClientRect().width}));
    ok(dr.open && dr.topic === 'zigbee2mqtt/Fake lamp' && dr.facts.some(f => /RetainedYes/.test(f)) && dr.facts.some(f => /QoS/.test(f)),
       V + 'the drawer: ' + JSON.stringify(dr).slice(0, 300));
    ok(/\n  "brightness": 180,\n/.test(dr.code) && dr.keys >= 6 && dr.on.indexOf('"ON"') >= 0 && dr.nums >= 3, V + 'pretty JSON, coloured: ' + dr.code.slice(0, 120));
    ok(vw[2] === 'phone' ? dr.w >= 389 : dr.w <= 600, V + 'the drawer\'s width: ' + dr.w);
    await shot(p, vw[2] + '-drawer.png');
    await p.keyboard.press('Escape');
    ok(await p.evaluate(() => document.getElementById('mqx-drawer').hidden), V + 'Esc closes the drawer');
    // the earlier messages of a topic that keeps changing
    await p.evaluate(() => mqxOpen('zigbee2mqtt/Fake climate'));
    await p.waitForFunction(() => MQX.detail && (MQX.detail.history || []).length >= 2, null, {timeout: 10000});
    await wait(300);
    const hist = await p.evaluate(() => Array.from(document.querySelectorAll('#mqx-dbody .mqx-hist details')).map(x => x.textContent));
    ok(hist.length >= 2 && /temperature/.test(hist[0]) && /\d\d:\d\d:\d\d/.test(hist[0]), V + 'earlier messages: ' + hist.slice(0, 2).join(' | '));
    await p.click('#mqx-dbody .mqx-hist details summary');
    await wait(1600);                             // newer messages arrive meanwhile: the one opened stays open
    ok(await p.evaluate(() => /"temperature"/.test((document.querySelector('#mqx-dbody .mqx-hist details[open] .mqx-code') || {}).textContent || '')),
       V + 'an earlier message opened, pretty');
    if (vw[2] === 'desktop') await shot(p, 'desktop-drawer-history.png');
    await p.click('#mqx-dclose');
    // the tree
    await p.click('#mqx-view button[data-view="tree"]');
    await wait(400);
    const tree = await p.evaluate(() => Array.from(document.querySelectorAll('#mqx-list .mqx-tn')).map(x => x._path));
    ok(tree.indexOf('zigbee2mqtt') >= 0 && tree.indexOf('zigbee2mqtt/bridge') >= 0 && tree.indexOf('zigbee2mqtt/bridge/state') < 0
       && tree.indexOf('shellies/fakeplug-01') >= 0, V + 'the tree, its first level open: ' + tree.join(','));
    await p.click('#mqx-list .mqx-tn.branch >> text=bridge');
    await wait(300);
    const tree2 = await p.evaluate(() => Array.from(document.querySelectorAll('#mqx-list .mqx-tn')).map(x => x._path));
    ok(tree2.indexOf('zigbee2mqtt/bridge/state') >= 0, V + 'a branch unfolded: ' + tree2.join(','));
    if (vw[2] === 'desktop') {
      await p.click('#mqx-list .mqx-tn.branch >> text=fakeplug-01');
      await wait(200);
      await p.click('#mqx-list .mqx-tn.branch >> text=relay');
      await wait(200);
    }
    await shot(p, vw[2] + '-tree.png');
    await p.evaluate(() => Array.from(document.querySelectorAll('#mqx-list .mqx-tn')).find(x => x._path === 'zigbee2mqtt/bridge/state').click());
    await p.waitForFunction(() => MQX.detail && MQX.detail.topic === 'zigbee2mqtt/bridge/state');
    ok(true, 'a leaf of the tree opens its drawer');
    await p.click('#mqx-dclose');
    await p.fill('#mqx-q', 'door contact');
    await wait(300);
    const tree3 = await p.evaluate(() => Array.from(document.querySelectorAll('#mqx-list .mqx-tn')).map(x => x._path));
    ok(tree3.join(',') === 'zigbee2mqtt,zigbee2mqtt/Fake door', V + 'a search opens the tree to what it found: ' + tree3.join(','));
    await p.fill('#mqx-q', '');
    await p.click('#mqx-view button[data-view="list"]');
    // Pause: the list stands still, the asking only keeps the look
    await p.click('#mqx-pause');
    const n0 = await p.evaluate(() => MQX.rows['zigbee2mqtt/Fake climate'].count);
    await wait(2500);
    const paused = await p.evaluate(() => ({n: MQX.rows['zigbee2mqtt/Fake climate'].count, pill: document.getElementById('mqx-pill-text').textContent}));
    ok(paused.n === n0 && /^Paused/.test(paused.pill), V + 'paused: ' + JSON.stringify(paused));
    await p.click('#mqx-pause');
    await p.waitForFunction(n => MQX.rows['zigbee2mqtt/Fake climate'].count > n, n0, {timeout: 8000});
    ok(true, 'it goes on');
    // a filter of our own
    await p.fill('#mqx-filter', 'shellies/#');
    await p.press('#mqx-filter', 'Enter');
    await p.waitForFunction(() => MQX.status && MQX.status.filter === 'shellies/#' && Object.keys(MQX.rows).length >= 3, null, {timeout: 10000});
    await wait(600);
    ok(await p.evaluate(() => Object.keys(MQX.rows).every(t => t.indexOf('shellies/') === 0)), V + 'only what the filter gives');
    await p.fill('#mqx-filter', 'bad/#/filter');
    await p.press('#mqx-filter', 'Enter');
    await wait(800);
    ok(await p.evaluate(() => document.getElementById('mqx-sub').classList.contains('bad')
       && /#/.test(document.getElementById('mqx-pill-text').textContent)), V + 'a bad filter is said');
    await p.fill('#mqx-filter', '#');
    await p.press('#mqx-filter', 'Enter');
    await p.waitForFunction(() => MQX.status && MQX.status.filter === '#' && Object.keys(MQX.rows).length >= 12, null, {timeout: 10000});
    // the browser tab hidden: no asking
    await p.evaluate(() => { Object.defineProperty(document, 'hidden', {configurable: true, get: () => true});
      document.dispatchEvent(new Event('visibilitychange')); });
    await wait(300);
    let n1 = asked.length;
    await wait(3500);
    ok(asked.length === n1, V + 'asked while the browser tab was hidden: ' + (asked.length - n1));
    await p.evaluate(() => { Object.defineProperty(document, 'hidden', {configurable: true, get: () => false});
      document.dispatchEvent(new Event('visibilitychange')); });
    await wait(500);
    ok(asked.length > n1, V + 'shown again, it asks again at once');
    // another tab: no asking
    await p.click('.tabs button[data-tab="events"]');
    await wait(300);
    n1 = asked.length;
    await wait(3500);
    ok(asked.length === n1, V + 'asked while another tab was shown: ' + (asked.length - n1));
    ok(!errors.length, V + 'page errors: ' + errors.join(' | '));
    await ctx.close();
  }
  await b.close();
  console.log(JSON.stringify(out));
})().catch(async e => { out.bad.push('the script: ' + (e && e.stack || e)); try { if (b) await b.close(); } catch (x) {} console.log(JSON.stringify(out)); });
