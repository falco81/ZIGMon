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
const shots2 = process.env.H_SHOTS2 || '';
const shot2 = async (p, name, loc, o) => {
  try {
    if (loc) { const bb = await loc.boundingBox(); await p.screenshot({path: shots2 + '/' + name, clip: {x: Math.max(0, bb.x - 8), y: Math.max(0, bb.y - 8),
      width: Math.min(bb.width + 16, p.viewportSize().width), height: (o && o.h) || bb.height + 16}}); }
    else await p.screenshot({path: shots2 + '/' + name, clip: o.clip});
    out.said.push('shot ' + name);
  } catch (e) { out.said.push('no shot ' + name + ': ' + e); }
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
    const filtersAsked = [];
    p.on('request', r => { if (/[?&]api=mqtt-explorer(&|$)/.test(r.url())) { asked.push(Date.now()); filtersAsked.push(new URL(r.url()).searchParams.get('filter') || ''); } });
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
    // ---- (5.88.1) the subscribed filters: chips, the menu at the pointer, suggestions as you type -----------------
    const chips = () => p.evaluate(() => Array.from(document.querySelectorAll('#mqx-fchips .mqx-fchip')).map(c => c._filter));
    const onFilters = list => p.waitForFunction(l => MQX.status && JSON.stringify((MQX.status.filters || []).slice().sort()) === JSON.stringify(l.slice().sort())
      && Object.keys(MQX.rows).length > 0, list, {timeout: 12000}).then(() => true, () => false);
    const askedFor = f => filtersAsked.indexOf(f) >= 0;
    let c0 = await chips();
    ok(c0.join('|') === '#' && await p.evaluate(() => !document.querySelector('#mqx-fchips .mqx-fchip button')
       && document.getElementById('mqx-filter').placeholder === '+ add a filter (2 left)'), V + 'one chip, #, no x; two left: ' + c0.join('|'));
    if (vw[2] === 'desktop') {
      // typing: the suggestions come from the topics heard, the typed part marked
      await p.click('#mqx-filter');
      await wait(150);
      const top = await p.evaluate(() => ({open: !document.getElementById('mqx-sug').hidden,
        rows: Array.from(document.querySelectorAll('#mqx-sug .mqx-sg-row')).map(r => r.dataset.filter)}));
      ok(top.open && top.rows.indexOf('zigbee2mqtt/#') >= 0 && top.rows.indexOf('shellies/#') >= 0 && top.rows.indexOf('tele/#') >= 0,
         V + 'focused: the top level: ' + JSON.stringify(top));
      const n0 = filtersAsked.length;
      await p.type('#mqx-filter', 'zigbee2mqtt/Fa', {delay: 15});
      await wait(250);
      const sg = await p.evaluate(() => ({rows: Array.from(document.querySelectorAll('#mqx-sug .mqx-sg-row')).map(r => ({f: r.dataset.filter, k: r.dataset.kind,
        b: (r.querySelector('.f b') || {}).textContent || '', meta: r.querySelector('.meta').textContent, on: r.classList.contains('on')})),
        heads: Array.from(document.querySelectorAll('#mqx-sug .mqx-sg-h')).map(h => h.textContent),
        ghost: document.getElementById('mqx-fghost').textContent, foot: (document.querySelector('#mqx-sug .mqx-sg-foot') || {}).textContent || ''}));
      const fs = sg.rows.map(r => r.f);
      ok(['zigbee2mqtt/Fake climate', 'zigbee2mqtt/Fake door', 'zigbee2mqtt/Fake lamp', 'zigbee2mqtt/Fake motion/#'].every(f => fs.indexOf(f) >= 0)
         && fs.indexOf('zigbee2mqtt/bridge/#') < 0, V + 'the next level under zigbee2mqtt/, only what starts Fa: ' + fs.join(','));
      ok(sg.rows.filter(r => r.f.indexOf('zigbee2mqtt/Fake') === 0).every(r => r.b === 'Fa') && sg.rows[0].on
         && /1 topic/.test(sg.rows.find(r => r.f === 'zigbee2mqtt/Fake lamp').meta) && /state ON/.test(sg.rows.find(r => r.f === 'zigbee2mqtt/Fake lamp').meta),
         V + 'the typed part marked, counts and a sample: ' + JSON.stringify(sg.rows.slice(0, 4)));
      ok(fs.indexOf('zigbee2mqtt/#') >= 0 && sg.heads.indexOf('Patterns') >= 0 && /^Next level under zigbee2mqtt\//.test(sg.heads[0]),
         V + 'a pattern row and the headings: ' + sg.heads.join(','));
      ok(sg.ghost === 'zigbee2mqtt/Fake climate' && /nothing is asked of the broker/.test(sg.foot), V + 'the ghost: ' + JSON.stringify(sg.ghost));
      if (shots2) { await p.mouse.move(1400, 880); await wait(200); await shot2(p, 'suggester.png', p.locator('#mqx-bar'), {h: 520}); }
      ok(filtersAsked.length === n0, V + 'typing asked the daemon with another filter: ' + filtersAsked.slice(n0).join(','));
      // Tab completes one level at a time
      await p.fill('#mqx-filter', '');
      await p.type('#mqx-filter', 'zigbee2mqtt/Fake m', {delay: 15});
      await wait(200);
      await p.keyboard.press('Tab');
      await wait(150);
      let v = await p.inputValue('#mqx-filter');
      ok(v === 'zigbee2mqtt/Fake motion/', V + 'Tab: one level: ' + v);
      ok(await p.evaluate(() => document.activeElement.id === 'mqx-filter'), V + 'Tab kept the focus in the input');
      // after a slash Enter would take everything under it (the ghost says #); up to the level below and Tab again
      ok(await p.textContent('#mqx-fghost') === 'zigbee2mqtt/Fake motion/#', V + 'after a slash the ghost is #: ' + await p.textContent('#mqx-fghost'));
      await p.keyboard.press('ArrowUp');
      await p.keyboard.press('Tab');
      await wait(150);
      v = await p.inputValue('#mqx-filter');
      ok(v === 'zigbee2mqtt/Fake motion/availability', V + 'Tab again: the topic: ' + v);
      // a bad filter: said at once, never sent
      await p.fill('#mqx-filter', '');
      await p.type('#mqx-filter', 'bad/#/filter', {delay: 10});
      await wait(150);
      await p.keyboard.press('Enter');
      await wait(700);
      const badS = await p.evaluate(() => ({hint: document.getElementById('mqx-fhint').textContent, shown: !document.getElementById('mqx-fhint').hidden,
        bad: document.getElementById('mqx-sub').classList.contains('bad')}));
      ok(badS.shown && badS.bad && /# may only stand alone as the last level/.test(badS.hint), V + 'a bad filter is said: ' + JSON.stringify(badS));
      ok(!askedFor('bad/#/filter') && (await chips()).join('|') === '#', V + 'a bad filter was sent: ' + filtersAsked.slice(-3).join(','));
      await p.fill('#mqx-filter', 'fake+/x');
      await wait(150);
      ok(/\+ may only stand alone/.test(await p.textContent('#mqx-fhint')), V + 'a bad +, said as it is typed');
      // Enter adds: it narrows # (no message twice), the daemon asked with the new filter
      await p.fill('#mqx-filter', '');
      await p.type('#mqx-filter', 'zigbee2mqtt/Fake m', {delay: 15});
      await wait(200);
      await p.keyboard.press('Tab');
      await wait(150);
      await p.keyboard.press('Enter');
      ok(await onFilters(['zigbee2mqtt/Fake motion/#']), V + 'Enter subscribed to the chosen row');
      ok(askedFor('zigbee2mqtt/Fake motion/#') && (await chips()).join('|') === 'zigbee2mqtt/Fake motion/#' && await p.inputValue('#mqx-filter') === '',
         V + 'a chip in place of #: ' + (await chips()).join('|'));
      ok(await p.evaluate(() => Object.keys(MQX.rows).every(t => t.indexOf('zigbee2mqtt/Fake motion/') === 0)), V + 'only what the filter gives');
      // typed, then Enter: what is typed; # takes the narrower one in
      await p.fill('#mqx-filter', 'shellies/#');
      await p.press('#mqx-filter', 'Enter');
      ok(await onFilters(['zigbee2mqtt/Fake motion/#', 'shellies/#']), V + 'a second filter');
      ok((await chips()).length === 2 && await p.evaluate(() => document.getElementById('mqx-filter').placeholder === '+ add a filter (1 left)'), V + 'two chips, one left');
      ok(await p.evaluate(() => Object.keys(MQX.rows).some(t => t.indexOf('shellies/') === 0) && Object.keys(MQX.rows).some(t => t.indexOf('zigbee2mqtt/Fake motion/') === 0)),
         V + 'the topics of both');
      await p.fill('#mqx-filter', 'tele/#');
      await p.press('#mqx-filter', 'Enter');
      ok(await onFilters(['zigbee2mqtt/Fake motion/#', 'shellies/#', 'tele/#']), V + 'a third filter');
      if (shots2) { await p.evaluate(() => document.getElementById('mqx-filter').blur()); await wait(300); await shot2(p, 'chips.png', p.locator('#mqx-bar')); }
      // three is the most: a fourth is refused, said, not sent
      await p.fill('#mqx-filter', 'fakehome/#');
      await p.press('#mqx-filter', 'Enter');
      await wait(600);
      ok((await chips()).length === 3 && !askedFor('fakehome/#') && /At most 3 filters/.test(await p.textContent('#mqx-fhint')),
         V + 'a fourth filter: ' + (await chips()).join('|') + ' / ' + await p.textContent('#mqx-fhint'));
      ok(await p.evaluate(() => document.getElementById('mqx-filter').placeholder === '+ narrow or replace a filter'), V + 'none left');
      // x takes one away, at once
      await p.fill('#mqx-filter', '');
      await p.click('#mqx-fchips .mqx-fchip:has-text("tele/#") button');
      ok(await onFilters(['zigbee2mqtt/Fake motion/#', 'shellies/#']), V + 'x removed tele/#');
      ok(filtersAsked[filtersAsked.length - 1].split('\n').sort().join('|') === 'shellies/#|zigbee2mqtt/Fake motion/#', V + 'asked without it: ' + JSON.stringify(filtersAsked.slice(-1)));
      // used lately
      await p.click('#mqx-filter');
      await wait(150);
      const rec = await p.evaluate(() => Array.from(document.querySelectorAll('#mqx-sug .mqx-sg-row[data-kind="recent"]')).map(r => r.dataset.filter));
      ok(rec.indexOf('tele/#') >= 0 && rec.indexOf('shellies/#') < 0, V + 'used lately: ' + rec.join(','));
      await p.keyboard.press('Escape');
      ok(await p.evaluate(() => document.getElementById('mqx-sug').hidden), V + 'Esc closes the suggestions');
      await p.fill('#mqx-filter', '#');
      await p.press('#mqx-filter', 'Enter');
      ok(await onFilters(['#']), V + '# takes every other in');
      ok((await chips()).join('|') === '#', V + 'back to #: ' + (await chips()).join('|'));
      await p.waitForFunction(() => Object.keys(MQX.rows).length >= 12, null, {timeout: 10000});
      await p.evaluate(() => document.getElementById('mqx-filter').blur());
      // ---- the right-click: the levels lit up to the one under the pointer, the menu there -----------------------------
      const segAt = async (t, i) => { await p.waitForFunction(t => Array.from(document.querySelectorAll('#mqx-list .mqx-row')).some(x => x._topic === t), t, {timeout: 10000}).catch(() => {});
        await wait(100);
        return segAt0(t, i); };
      const segAt0 = (t, i) => p.evaluate(([t, i]) => {
        const r = Array.from(document.querySelectorAll('#mqx-list .mqx-row')).find(x => x._topic === t);
        if (!r) return null;
        r.scrollIntoView({block: 'center'});
        const sg = Array.from(r.querySelectorAll('.mqx-t .seg')).find(x => x._i === i);
        const b = sg.getBoundingClientRect();
        return {x: b.left + Math.min(8, b.width / 2), y: b.top + b.height / 2};
      }, [t, i]);
      const menu = () => p.evaluate(() => { const m = document.getElementById('mqx-menu');
        if (!m) return {open: false};
        return {open: !m.hidden, head: (m.querySelector('.mqx-menu-h') || {}).textContent,
          items: Array.from(m.querySelectorAll('.mqx-mi')).map(b => ({act: b.dataset.act, f: b.dataset.filter || '', n: b.querySelector('.n').textContent,
            off: b.disabled, tx: b.querySelector('.tx').textContent})),
          hl: Array.from(document.querySelectorAll('#mqx-list .seg.hl')).map(x => x.textContent),
          focus: (document.activeElement && document.activeElement.dataset && document.activeElement.dataset.act) || '',
          r: (() => { const b = m.getBoundingClientRect(); return {l: b.left, t: b.top, r: b.right, b: b.bottom}; })(),
          drawer: !document.getElementById('mqx-drawer').hidden}; });
      const T = 'shellies/fakeplug-01/relay/0/power';
      let at2 = await segAt(T, 1);
      await p.mouse.click(at2.x, at2.y, {button: 'right'});
      await wait(150);
      let m = await menu();
      const want = await p.evaluate(() => ({under: Object.keys(MQX.rows).filter(t => t.indexOf('shellies/fakeplug-01/') === 0).length,
        plus: Object.keys(MQX.rows).filter(t => /^shellies\/[^/]+\/relay\/0\/power$/.test(t)).length}));
      const it = a => (m.items || []).find(x => x.act === a) || {};
      ok(m.open && m.head === 'shellies/fakeplug-01' && m.hl.join('|') === 'shellies|fakeplug-01' && !m.drawer,
         V + 'right-click on a level: its path, lit: ' + JSON.stringify({open: m.open, head: m.head, hl: m.hl, drawer: m.drawer}));
      ok(it('branch').f === 'shellies/fakeplug-01/#' && it('branch').n === want.under + ' topics' && want.under === 3,
         V + 'subscribe the branch, with its count: ' + JSON.stringify(it('branch')) + ' ' + JSON.stringify(want));
      ok(it('exact').f === T && it('exact').n === '1 topic', V + 'just this topic: ' + JSON.stringify(it('exact')));
      ok(it('plus').f === 'shellies/+/relay/0/power' && it('plus').n === want.plus + ' topic' + (want.plus === 1 ? '' : 's'), V + 'the + item: ' + JSON.stringify(it('plus')));
      ok(it('replace').f === 'shellies/fakeplug-01/#' && it('find') && it('copy') && m.focus === 'branch', V + 'replace, search, copy, the first focused: ' + JSON.stringify(m.items.map(x => x.act)) + ' ' + m.focus);
      ok(/in place of #/.test(it('branch').tx), V + 'it says it narrows #: ' + it('branch').tx);
      ok(m.r.l >= 0 && m.r.t >= 0 && m.r.r <= vw[0] && m.r.b <= vw[1], V + 'the menu inside the window: ' + JSON.stringify(m.r));
      if (shots2) await shot2(p, 'context-menu.png', null, {clip: {x: 0, y: Math.max(0, m.r.t - 140), width: 1000, height: Math.min(560, vw[1] - Math.max(0, m.r.t - 140))}});
      await p.keyboard.press('ArrowDown');
      m = await menu();
      ok(m.focus === 'exact', V + 'ArrowDown: the next item: ' + m.focus);
      await p.keyboard.press('Escape');
      m = await menu();
      ok(!m.open && !m.hl.length && !m.drawer, V + 'Esc closes the menu (and nothing else): ' + JSON.stringify(m).slice(0, 160));
      // on the leaf, the + takes the device's place; a click outside closes it
      at2 = await segAt('zigbee2mqtt/Fake motion/availability', 2);
      await p.mouse.click(at2.x, at2.y, {button: 'right'});
      await wait(120);
      m = await menu();
      ok(m.head === 'zigbee2mqtt/Fake motion/availability' && m.hl.length === 3 && it('plus').f === 'zigbee2mqtt/+/availability',
         V + 'on the leaf: ' + JSON.stringify({head: m.head, plus: it('plus')}));
      await p.mouse.click(5, 5);
      await wait(100);
      ok(!(await menu()).open, V + 'a click outside closes it');
      // the context-menu key on a focused row opens it at the row
      await p.evaluate(t => Array.from(document.querySelectorAll('#mqx-list .mqx-row')).find(x => x._topic === t).focus(), T);
      await p.keyboard.press('Shift+F10');
      await wait(120);
      m = await menu();
      ok(m.open && m.head === 'shellies/fakeplug-01/relay/0', V + 'Shift+F10 at the row: ' + m.head);
      await p.keyboard.press('Escape');
      ok(await p.evaluate(t => document.activeElement && document.activeElement._topic === t, T), V + 'the focus back on the row');
      // a left click still opens the drawer
      await p.evaluate(t => Array.from(document.querySelectorAll('#mqx-list .mqx-row')).find(x => x._topic === t).click(), T);
      await p.waitForFunction(t => MQX.detail && MQX.detail.topic === t, T);
      ok(!(await menu()).open, V + 'a left click: the drawer, no menu');
      // the drawer's ladder
      await wait(200);
      const lad = await p.evaluate(() => Array.from(document.querySelectorAll('#mqx-ladder .mqx-lad-r')).map(r => ({f: r.dataset.filter,
        s: r.querySelector('.s').textContent, b: (r.querySelector('button') || {}).textContent || '', on: r.classList.contains('on')})));
      ok(lad.map(x => x.f).join('|') === T + '|shellies/fakeplug-01/relay/0/#|shellies/fakeplug-01/#|shellies/#|shellies/+/relay/0/power'
         && /the device · 3 topics/.test(lad[2].s) && lad.every(x => x.b === 'Subscribe'), V + 'the ladder: ' + JSON.stringify(lad));
      if (shots2) await shot2(p, 'drawer-ladder.png', p.locator('#mqx-drawer'));
      await p.click('#mqx-ladder .mqx-lad-r[data-filter="shellies/+/relay/0/power"] button');
      ok(await onFilters(['shellies/+/relay/0/power']), V + 'the ladder subscribed to the + filter');
      await p.waitForFunction(t => !document.getElementById('mqx-drawer').hidden && MQX.open === t
        && document.querySelector('#mqx-ladder .mqx-lad-r.on[data-filter="shellies/+/relay/0/power"]'), T, {timeout: 8000}).catch(() => {});
      ok(await p.evaluate(t => !document.getElementById('mqx-drawer').hidden && MQX.open === t
        && /Subscribed/.test((document.querySelector('#mqx-ladder .mqx-lad-r.on') || {}).textContent || ''), T), V + 'the drawer stays, its rung marked Subscribed');
      await p.click('#mqx-dclose');
      // subscribing from the menu adds a chip; three in use: Replace still works
      await p.fill('#mqx-filter', 'zigbee2mqtt/#'); await p.press('#mqx-filter', 'Enter');
      ok(await onFilters(['shellies/+/relay/0/power', 'zigbee2mqtt/#']), V + 'typed a second');
      await p.fill('#mqx-filter', 'tele/#'); await p.press('#mqx-filter', 'Enter');
      ok(await onFilters(['shellies/+/relay/0/power', 'zigbee2mqtt/#', 'tele/#']), V + 'typed a third');
      await p.evaluate(() => document.getElementById('mqx-filter').blur());
      await p.waitForFunction(() => Array.from(document.querySelectorAll('#mqx-list .mqx-row')).some(x => x._topic === 'zigbee2mqtt/Fake motion/availability'));
      at2 = await segAt('zigbee2mqtt/Fake motion/availability', 1);
      await p.mouse.click(at2.x, at2.y, {button: 'right'});
      await wait(120);
      m = await menu();
      ok(!it('branch').off && /in place of zigbee2mqtt\/#/.test(it('branch').tx) && !it('replace').off, V + 'with three, narrowing one is offered: ' + JSON.stringify(m.items).slice(0, 300));
      await p.click('#mqx-menu .mqx-mi[data-act="branch"]');
      ok(await onFilters(['shellies/+/relay/0/power', 'zigbee2mqtt/Fake motion/#', 'tele/#']), V + 'the menu narrowed a chip');
      ok(askedFor(['shellies/+/relay/0/power', 'tele/#', 'zigbee2mqtt/Fake motion/#'].join('\n')) || filtersAsked.some(f => f.split('\n').sort().join('|') === 'shellies/+/relay/0/power|tele/#|zigbee2mqtt/Fake motion/#'),
         V + 'the daemon asked with it: ' + filtersAsked.slice(-1));
      // a filter of three, all used, and a subscribe the menu cannot add: said, with Replace offered
      const full = await p.evaluate(() => { MQX.rows['fakehome/x/y'] = MQX.rows['tele/fakesonoff/LWT'] && Object.assign({}, MQX.rows['tele/fakesonoff/LWT'], {topic: 'fakehome/x/y'});
        const made = mqxMenuItems('fakehome/x/y', 0); delete MQX.rows['fakehome/x/y'];
        return made.items.filter(x => !x.sep).map(x => ({act: x.act, off: !!x.off, why: x.why || ''})); });
      ok(full.find(x => x.act === 'branch').off && /3 filters in use/.test(full.find(x => x.act === 'branch').why) && !full.find(x => x.act === 'replace').off,
         V + 'three in use: subscribe off with a reason, Replace on: ' + JSON.stringify(full));
      at2 = await segAt('zigbee2mqtt/Fake motion/availability', 0);
      await p.mouse.click(at2.x, at2.y, {button: 'right'});
      await wait(120);
      await p.click('#mqx-menu .mqx-mi[data-act="replace"]');
      ok(await onFilters(['zigbee2mqtt/#']), V + 'Replace: one filter');
      ok((await chips()).join('|') === 'zigbee2mqtt/#', V + 'one chip after Replace: ' + (await chips()).join('|'));
      // the tree: right-click a branch
      await p.click('#mqx-view button[data-view="tree"]');
      await wait(400);
      await p.waitForFunction(() => Array.from(document.querySelectorAll('#mqx-list .mqx-tn')).some(x => x._path === 'zigbee2mqtt/bridge'), null, {timeout: 10000}).catch(() => {});
      const tb = await p.evaluate(() => { const r = Array.from(document.querySelectorAll('#mqx-list .mqx-tn')).find(x => x._path === 'zigbee2mqtt/bridge');
        const b = r.querySelector('.nm').getBoundingClientRect(); return {x: b.left + 4, y: b.top + b.height / 2}; });
      await p.mouse.click(tb.x, tb.y, {button: 'right'});
      await wait(150);
      m = await menu();
      ok(m.open && m.head === 'zigbee2mqtt/bridge' && it('branch').f === 'zigbee2mqtt/bridge/#' && it('branch').n === '2 topics' && !it('exact').f
         && await p.evaluate(() => !!document.querySelector('#mqx-list .mqx-tn.mhl')), V + 'the tree: a branch\'s menu: ' + JSON.stringify(m.items || []).slice(0, 300));
      await p.keyboard.press('Escape');
      await p.click('#mqx-view button[data-view="list"]');
      await p.fill('#mqx-filter', '#'); await p.press('#mqx-filter', 'Enter');
      ok(await onFilters(['#']), V + 'back to #');
      await p.waitForFunction(() => Object.keys(MQX.rows).length >= 12, null, {timeout: 10000});
    } else {
      // a phone: the chips, the input and its suggestions inside the window
      await p.click('#mqx-filter');
      await p.type('#mqx-filter', 'zigbee2mqtt/', {delay: 15});
      await wait(250);
      const g = await p.evaluate(() => { const r = document.getElementById('mqx-sug').getBoundingClientRect();
        return {open: !document.getElementById('mqx-sug').hidden, l: r.left, r: r.right, n: document.querySelectorAll('#mqx-sug .mqx-sg-row').length,
                doc: document.documentElement.scrollWidth, win: window.innerWidth}; });
      ok(g.open && g.n >= 4 && g.l >= 0 && g.r <= g.win + 1 && g.doc <= g.win + 1, V + 'the suggestions fit: ' + JSON.stringify(g));
      if (shots2) { await p.evaluate(() => document.getElementById('mqx-bar').scrollIntoView({block: 'start'})); await wait(250);
        await shot2(p, 'phone-suggester.png', p.locator('#mqx-bar'), {h: 700}); }
      await p.keyboard.press('Escape');
      await p.fill('#mqx-filter', '');
      await p.evaluate(() => document.getElementById('mqx-filter').blur());
    }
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
