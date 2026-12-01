// The page half of test/review563_esp_text_cards.py: the Wi-Fi sniffer's cards and the lock's "Last command" (no
// thermometer, the words under the values, "Evil twin" on a chip, the alert's sentence and the station addresses at
// the size of text and inside their cards), a temperature as it was, and the Rearrange bar's sorts (A-Z, Z-A, type,
// room, Undo; saved, still so after a reload) - on a desktop and a phone, screenshots into cfg.shots.
// Prints {bad, said, checked}.
const { chromium } = require('playwright');
const fs = require('fs');
const cfg = JSON.parse(process.env.H_CFG);
const out = {bad: [], said: [], checked: 0};
const ok = (cond, what) => { out.checked++; if (!cond) out.bad.push(what); return cond; };
const wait = (ms) => new Promise((r) => setTimeout(r, ms));
fs.mkdirSync(cfg.shots, {recursive: true});
const THERMO = 'M12 3.5a2.5 2.5 0 0 0-2.5 2.5v8.2';
// the words of the types, as the bar's sort by type uses them (A-Z by these, then by name)
const KIND_WORDS = {
  thermo: 'Temperature & humidity', contact: 'Doors & windows', motion: 'Motion & presence', valve: 'Radiator valves',
  lock: 'Locks', relay: 'Switches', cover: 'Blinds', tv: 'TVs', knob: 'Knobs & dimmers', button: 'Buttons',
  wifi: 'Wi-Fi sniffer', wifialert: 'Wi-Fi sniffer', ap: 'Access points', modem: 'Modem',
  router: 'Gateways & routers', coordinator: 'Gateways & routers', gateway: 'Gateways & routers', espgw: 'Gateways & routers',
  sslproxy: 'Server & proxy', plug: 'Sockets', light: 'Lights', sgroup: 'Groups', person: 'People', sensor: 'Other sensors'};
const coll = new Intl.Collator('cs', {numeric: true, sensitivity: 'base'});

// one card, measured: its art, the words under its values, the leaves in a big font, what sticks out
const cardFacts = (id) => {
  // the words on hover: a title, or (the page's own panel) what it took from one
  const hoverWords = (x) => { const h = x.closest('[title],[data-said]'); return h ? (h.getAttribute('title') || h.dataset.said || '') : ''; };
  const c = document.querySelector('.dev[data-esp="' + id + '"]');
  if (!c) return null;
  const cr = c.getBoundingClientRect();
  const leaves = Array.from(c.querySelectorAll('*')).filter((x) => !x.children.length && x.textContent.trim() && x.getClientRects().length);
  const art = c.querySelector('.esp-dev-art');
  const main = c.querySelector('.readings > .reading');
  return {
    art: art ? art.innerHTML : '', text: c.innerText,
    labels: Array.from(c.querySelectorAll('.readings > .reading > .l')).map((x) => x.textContent.trim()),
    mainV: main && main.querySelector('.v') ? main.querySelector('.v').textContent.trim() : '',
    mainL: main && main.querySelector('.l') ? main.querySelector('.l').textContent.trim() : '',
    mainFont: main && main.querySelector('.v') ? getComputedStyle(main.querySelector('.v')).fontSize : '',
    big: leaves.filter((x) => parseFloat(getComputedStyle(x).fontSize) >= 17).map((x) => x.textContent.trim()),
    leaves: leaves.map((x) => ({t: x.textContent.trim(), fs: parseFloat(getComputedStyle(x).fontSize), h: x.getBoundingClientRect().height,
                                lh: parseFloat(getComputedStyle(x).lineHeight) || parseFloat(getComputedStyle(x).fontSize) * 1.4,
                                title: hoverWords(x)})),
    sw: c.scrollWidth, cw: c.clientWidth,
    rsw: (c.querySelector('.readings') || {}).scrollWidth || 0, rcw: (c.querySelector('.readings') || {}).clientWidth || 0,
    out: leaves.filter((x) => { const r = x.getBoundingClientRect(); return r.right > cr.right + 1 || r.left < cr.left - 1; }).map((x) => x.textContent.slice(0, 40)),
    chips: Array.from(c.querySelectorAll('.esp-chip')).map((x) => x.className + ':' + x.textContent),
  };
};

(async () => {
  const b = await chromium.launch();
  for (const vw of [[1440, 900, 'desktop'], [390, 844, 'phone']]) {
    const desk = vw[2] === 'desktop';
    const ctx = await b.newContext({viewport: {width: vw[0], height: vw[1]}, colorScheme: 'dark', deviceScaleFactor: 2});
    const p = await ctx.newPage();
    const errors = [];
    p.on('pageerror', (e) => errors.push(String(e).slice(0, 300)));
    p.setDefaultTimeout(30000);
    const V = vw[2] + ': ';
    const shot = async (name, sel) => {
      try {
        const path = cfg.shots + '/' + vw[2] + '-' + name + '.png';
        if (sel) { const e = await p.$(sel); await e.scrollIntoViewIfNeeded(); await e.screenshot({path}); } else await p.screenshot({path, fullPage: true});
      } catch (e) { out.said.push('shot ' + name + ': ' + String(e).slice(0, 160)); }
    };
    const id = (eid) => 'esp:' + cfg.gw + ':' + eid;
    try {
      await p.goto(cfg.base + '/');
      await p.evaluate(async (pw) => fetch('?api=login', {method: 'POST', credentials: 'same-origin',
        headers: {'Content-Type': 'application/json'}, body: JSON.stringify({name: 'owner', password: pw})}), cfg.password);
      await p.goto(cfg.base + '/?r=1');
      await p.waitForFunction(() => window.STATE && STATE.status, null, {timeout: 20000});
      await p.evaluate(() => showTab('sensors'));
      await p.waitForSelector('#sensor-cards .dev[data-esp="' + id('wifisniff.alerts') + '"]', {timeout: 20000});
      await wait(600);

      // ---- the sniffer's cards ----
      const words = {aps: 'access points', stations: 'stations', alerts: 'alerts', busiest: 'channel', quietest: 'channel', own_util: 'utilisation'};
      for (const k of Object.keys(words)) {
        const f = await p.evaluate(cardFacts, id('wifisniff.' + k));
        if (!ok(f, V + k + ': no card')) continue;
        ok(f.art && f.art.indexOf(THERMO) < 0, V + k + ': a thermometer on the Wi-Fi sniffer\'s card');
        ok(!f.labels.some((l) => /^reading$/i.test(l)), V + k + ': "reading" under a value: ' + f.labels.join(' | '));
        ok(f.mainL === words[k], V + k + ': the word under the big value "' + f.mainL + '", not "' + words[k] + '"');
        ok(f.sw <= f.cw + 1 && f.rsw <= f.rcw + 1, V + k + ': wider than its card ' + f.sw + '/' + f.cw + ' ' + f.rsw + '/' + f.rcw);
        ok(!f.out.length, V + k + ': text past the card\'s edge: ' + f.out.join(' | '));
      }
      const aps = await p.evaluate(cardFacts, id('wifisniff.aps'));
      ok(aps && aps.mainV === '23' && aps.mainFont === '28px', V + 'the access points: 23 in the big figure: ' + (aps && aps.mainV + ' ' + aps.mainFont));
      ok(aps && aps.labels.indexOf('Hidden networks') > 0 && aps.labels.indexOf('Open networks') > 0, V + 'hidden / open as small figures: ' + (aps && aps.labels));
      const busy = await p.evaluate(cardFacts, id('wifisniff.busiest'));
      ok(busy && busy.mainV === '1' && busy.labels.indexOf('Utilisation') > 0, V + 'the busiest channel: 1, utilisation beside: ' + (busy && busy.mainV + ' ' + busy.labels));
      const own = await p.evaluate(cardFacts, id('wifisniff.own_util'));
      ok(own && /^24\.2/.test(own.mainV) && own.labels.indexOf('Channel') > 0, V + 'own utilisation 24.2 %, its channel beside: ' + (own && own.mainV + ' ' + own.labels));

      // the alerts: "Evil twin" on a warn chip with its age, the sentence at the size of text, three lines at most
      const al = await p.evaluate(cardFacts, id('wifisniff.alerts'));
      if (ok(al, V + 'no alerts card')) {
        ok(al.text.indexOf('evil_twin') < 0, V + 'the raw "evil_twin" shown');
        ok(al.chips.some((c) => /\bwarn\b/.test(c) && /Evil twin/.test(c)), V + '"Evil twin" not on a warn chip: ' + al.chips);
        ok(/5 min ago|4 min ago|6 min ago/.test(al.text), V + 'the alert\'s age not beside it: ' + al.text.replace(/\n/g, ' | '));
        ok(al.mainV === '26' && al.mainL === 'alerts', V + 'the count of alerts: ' + al.mainV + ' ' + al.mainL);
        const s = al.leaves.find((x) => x.t.indexOf('Your network') === 0);
        if (ok(s, V + 'the alert\'s sentence not on the card')) {
          ok(s.fs <= 15, V + 'the alert\'s sentence in a big font: ' + s.fs);
          ok(s.h <= s.lh * 3 + 2, V + 'the alert\'s sentence on more than three lines: ' + s.h + ' / ' + s.lh);
          ok(s.title === cfg.alert, V + 'the whole sentence not on hover: ' + s.title);
        }
        ok(!al.big.some((t) => /Your network/.test(t)), V + 'the sentence in the big figure');
      }
      // the stations: 128, randomised 90; the addresses small, the first three and "+10 more", all on hover
      const sta = await p.evaluate(cardFacts, id('wifisniff.stations'));
      if (ok(sta, V + 'no stations card')) {
        ok(sta.mainV === '128' && sta.labels.indexOf('Randomised addresses') > 0, V + 'stations 128, randomised beside: ' + sta.labels);
        const macs = sta.leaves.filter((x) => /^02:00:5E/.test(x.t));
        ok(macs.length === 3 && macs.every((x) => x.fs <= 13), V + 'the first three addresses, small: ' + JSON.stringify(macs.map((x) => x.t + ' ' + x.fs)));
        ok(sta.leaves.some((x) => x.t === '+10 more'), V + 'no "+10 more"');
        ok(!sta.big.some((t) => /02:00:5E/.test(t)) && sta.text.indexOf(cfg.macs[6]) < 0, V + 'the addresses dumped on the card');
        ok(macs.length && cfg.macs.every((m) => macs[0].title.indexOf(m) >= 0), V + 'not every address on hover');
      }
      // a temperature as it was
      const t = await p.evaluate(cardFacts, id('climate.k2'));
      ok(t && t.mainV.indexOf('20.5') === 0 && t.mainFont === '28px', V + 'a temperature changed: ' + (t && t.mainV + ' ' + t.mainFont));
      ok(t && t.art.indexOf(THERMO) >= 0, V + 'a temperature lost its thermometer');
      // the lock's "Last command": wrapped text, not the figure
      let lockTab = await p.evaluate((i) => !!document.querySelector('#sensor-cards .dev[data-esp="' + i + '"]'), id('yeelock.front'));
      if (!lockTab) { await p.evaluate(() => showTab('buttons')); await p.waitForSelector('.dev[data-esp="' + id('yeelock.front') + '"]', {timeout: 10000}).catch(() => {}); await wait(300); }
      const lk = await p.evaluate(cardFacts, id('yeelock.front'));
      if (ok(lk, V + 'no lock card')) {
        const s = lk.leaves.find((x) => x.t.indexOf('connect 1311') === 0);
        ok(s && s.fs <= 15 && s.h <= s.lh * 3 + 2, V + 'the lock\'s last command in a big font or too long: ' + JSON.stringify(s));
        ok(lk.labels.indexOf('Last command') >= 0, V + 'no "Last command" label: ' + lk.labels);
        ok(lk.sw <= lk.cw + 1 && !lk.out.length, V + 'the lock card overflows: ' + lk.out);
        await shot('lock-card', '.dev[data-esp="' + id('yeelock.front') + '"]');
      }
      await p.evaluate(() => showTab('sensors'));
      await wait(400);
      for (const k of ['alerts', 'stations', 'aps', 'busiest', 'own_util']) await shot('card-' + k, '.dev[data-esp="' + id('wifisniff.' + k) + '"]');
      await shot('card-temperature', '.dev[data-esp="' + id('climate.k2') + '"]');
      await p.evaluate(() => window.scrollTo(0, 0));
      await shot('sensors');
      ok(await p.evaluate(() => document.documentElement.scrollWidth <= innerWidth + 1), V + 'the page wider than the window');

      // ---- the Rearrange bar ----
      const barShown = () => p.evaluate(() => { const b = document.getElementById('arrange-bar'); return !!b && !b.hidden && !!b.getClientRects().length; });
      ok(!(await barShown()), V + 'the sort bar shown while Rearrange is off');
      await p.click('#arrangepill');
      await p.waitForFunction(() => { const b = document.getElementById('arrange-bar'); return b && !b.hidden; }, null, {timeout: 5000}).catch(() => {});
      if (!ok(await barShown(), V + 'no sort bar while rearranging')) throw new Error('no bar');
      const bar = await p.evaluate(() => {
        const b = document.getElementById('arrange-bar');
        return {sorts: Array.from(b.querySelectorAll('button')).filter((x) => !x.hidden).map((x) => x.dataset.sort),
                undo: b.querySelector('[data-sort="undo"]').disabled, before: b.nextElementSibling && b.nextElementSibling.id,
                w: b.getBoundingClientRect().right <= innerWidth + 1};
      });
      ok(bar.sorts.join() === 'az,za,type,room,undo', V + 'the bar\'s buttons: ' + bar.sorts);
      ok(bar.undo === true, V + 'Undo before any sort');
      ok(bar.before === 'sensor-cards', V + 'the bar not above the cards: ' + bar.before);
      ok(bar.w, V + 'the bar wider than the window');
      await shot('rearrange-bar', '#arrange-bar');
      await shot('sensors-rearranging');
      if (desk) {
        const order = () => p.evaluate(() => Array.from(document.querySelectorAll('#sensor-cards > [data-okey]')).map((c) => {
          const d = deviceById(c.dataset.okey);
          return {k: c.dataset.okey, name: d ? d.name : c.dataset.okey, cat: d ? deviceCategory(d) : 'sensor'};
        }));
        const press = async (s) => {
          const resp = p.waitForResponse((r) => /order/.test(r.url()) && r.request().method() === 'POST', {timeout: 8000}).catch(() => null);
          await p.click('#arrange-bar [data-sort="' + s + '"]');
          const r = await resp;
          await wait(500);
          return r ? r.status() : 0;
        };
        const names = (o) => o.map((x) => x.name);
        const o0 = await order();
        const az = names(o0).slice().sort(coll.compare);
        ok(await press('az') === 200, V + 'A-Z not saved');
        let o = names(await order());
        ok(o.join('|') === az.join('|'), V + 'A-Z: ' + o.join(', '));
        ok(o.indexOf('Okno-2') < o.indexOf('Okno-10') && o.indexOf('Router') < o.indexOf('Router2') && o.indexOf('Čidlo-2') < o.indexOf('Čidlo-10'),
           V + 'numbers in names not natural: ' + o.join(', '));
        ok(o.indexOf('Čidlo-2') > o.findIndex((n) => /^C[a-z]/.test(n)) && o.indexOf('Čidlo-10') < o.indexOf('Hall'), V + 'Č not between C and H: ' + o.join(', '));
        ok(await p.evaluate(() => !document.querySelector('#arrange-bar [data-sort="undo"]').disabled), V + 'Undo not offered after a sort');
        ok(await press('za') === 200, V + 'Z-A not saved');
        o = names(await order());
        ok(o.join('|') === az.slice().reverse().join('|'), V + 'Z-A: ' + o.join(', '));
        ok(await press('type') === 200, V + 'by type not saved');
        const ot = await order();
        const wantT = ot.slice().sort((a, b) => coll.compare(KIND_WORDS[a.cat] || KIND_WORDS.sensor, KIND_WORDS[b.cat] || KIND_WORDS.sensor) || coll.compare(a.name, b.name));
        ok(names(ot).join('|') === names(wantT).join('|'), V + 'by type: ' + ot.map((x) => x.cat + ':' + x.name).join(', '));
        const wi = ot.map((x, i) => (/wifisniff/.test(x.k) ? i : -1)).filter((i) => i >= 0);
        ok(wi.length === 6 && wi[5] - wi[0] === 5, V + 'the Wi-Fi sniffer\'s cards not together: ' + wi);
        ok(names(ot).indexOf('Okno-2') < names(ot).indexOf('Hall'), V + 'Doors & windows not before Gateways: ' + names(ot).join(', '));
        await shot('sorted-by-type');
        // Undo: back to Z-A, saved
        ok(await press('undo') === 200, V + 'Undo not saved');
        o = names(await order());
        ok(o.join('|') === az.slice().reverse().join('|'), V + 'Undo did not put Z-A back: ' + o.join(', '));
        // a reload: the order is the daemon's
        await p.goto(cfg.base + '/?r=2');
        await p.waitForFunction(() => window.STATE && STATE.status, null, {timeout: 20000});
        await p.evaluate(() => showTab('sensors'));
        await p.waitForSelector('#sensor-cards .dev[data-esp="' + id('wifisniff.alerts') + '"]', {timeout: 20000});
        await wait(500);
        o = names(await order());
        ok(o.join('|') === az.slice().reverse().join('|'), V + 'after a reload not Z-A: ' + o.join(', '));
        ok(!(await barShown()), V + 'the bar after a reload, Rearrange off');
        await p.click('#arrangepill');
        await p.waitForFunction(() => { const b = document.getElementById('arrange-bar'); return b && !b.hidden; }, null, {timeout: 5000}).catch(() => {});
        ok(await p.evaluate(() => document.querySelector('#arrange-bar [data-sort="undo"]').disabled), V + 'Undo offered after a reload');
        // by room: Kuchyň (Čidlo-10, Router), Obývák (Okno-2), then the rest by name
        ok(await press('room') === 200, V + 'by room not saved');
        o = names(await order());
        const rest = az.filter((n) => ['Čidlo-10', 'Router', 'Okno-2'].indexOf(n) < 0);
        ok(o.join('|') === ['Čidlo-10', 'Router', 'Okno-2'].concat(rest).join('|'), V + 'by room: ' + o.join(', '));
        // Rearrange off: the bar goes, and Undo with it
        await p.click('#arrangepill');
        await wait(300);
        ok(!(await barShown()), V + 'the bar stays after Rearrange off');
        await p.click('#arrangepill');
        await wait(300);
        ok(await p.evaluate(() => document.querySelector('#arrange-bar [data-sort="undo"]').disabled), V + 'Undo kept past Rearrange off');
        // the Overview: the same bar above its cards, A-Z saved as its layout
        await p.evaluate(() => showTab('overview'));
        await p.waitForSelector('#overview-custom > [data-okey]', {timeout: 10000}).catch(() => {});
        await wait(400);
        ok(await barShown() && await p.evaluate(() => document.getElementById('arrange-bar').nextElementSibling.id === 'overview-custom'),
           V + 'no sort bar on the Overview');
        const ov = () => p.evaluate(() => Array.from(document.querySelectorAll('#overview-custom > [data-okey]')).map((c) => (deviceById(c.dataset.okey) || {}).name || c.dataset.okey));
        const ov0 = await ov();
        const resp = p.waitForResponse((r) => /overview-layout/.test(r.url()), {timeout: 8000}).catch(() => null);
        await p.click('#arrange-bar [data-sort="za"]');
        ok(!!(await resp), V + 'the Overview\'s sort not saved');
        await wait(600);
        const ov1 = await ov();
        ok(ov1.length === ov0.length && ov1.join('|') === ov0.slice().sort(coll.compare).reverse().join('|'), V + 'the Overview Z-A: ' + ov1.join(', '));
        await shot('overview-sorted');
        await p.evaluate(() => showTab('history'));
        await wait(300);
        ok(!(await barShown()), V + 'the sort bar on a tab without cards to sort');
      }
      ok(await p.evaluate(() => document.documentElement.scrollWidth <= innerWidth + 1), V + 'the page wider than the window (rearranging)');
      ok(!errors.length, V + 'page errors: ' + errors.join(' | '));
    } catch (e) {
      ok(false, V + 'the run: ' + String(e).slice(0, 400));
    }
    await ctx.close();
  }
  await b.close();
  console.log(JSON.stringify(out));
})();
