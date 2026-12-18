// The page half of test/review563_module_switch_ui.py: every module page of the gateway's web UI has one switch,
// the same bar at the top (.card.mod-switch: the module's icon, "<Module> is on/off", one line, the toggle), on the
// generic board and the SLZB-06Mg26U, on a desktop and a phone. No other master toggle and no "is off" banner on
// the page. The bar's toggle calls the module's own endpoint: /m/<id>/enabled, or (ir, rf433, lightremote, gpio, i2c, onewire, localrules: they keep
// their switch with their settings) /m/<id>/settings with "enabled" and the pins as typed. Off without pins, the
// Infrared and 433 MHz bars' toggles are disabled and the bars say why ("Set the pins below first", or the board's
// "no free GPIO header"), until the pins are typed in.
// Prints one JSON line: {bad: [...], said: [...], checked: n}.
const { chromium } = require('playwright');
const cfg = JSON.parse(process.env.H_CFG);
const out = {bad: [], said: [], checked: 0};
const ok = (cond, what) => { out.checked++; if (!cond) out.bad.push(what); return cond; };
const OWN = ['ir', 'rf433', 'lightremote', 'gpio', 'i2c', 'onewire', 'localrules'];   // ownsSwitch()
// every module page there is, on both boards (the EFR32 radio on the SLZB only); the Wi-Fi sniffer switches by
// /m/wifisniff/enabled (its page draws all of its settings, but the switch is the Wi-Fi mode's: not with them)
const PAGES = ['yeelock', 'led', 'blesense', 'blepresence', 'button', 'health', 'ir', 'rf433', 'lightremote', 'gpio', 'i2c',
  'onewire', 'localrules', 'wifisniff', 'blehid'];

async function api(port, path, body) {
  const r = await fetch('http://127.0.0.1:' + port + '/api' + path, body ? {method: 'POST', headers: {'Content-Type': 'application/json'}, body: JSON.stringify(body)} : {});
  return r.json();
}

// in the page: the bar(s) and every other switch that would be a master one
function layout() {
  const view = document.querySelector('#view');
  const bars = Array.from(view.querySelectorAll('.mod-switch'));
  const name = document.querySelector('#title, h1') ? (document.querySelector('#title, h1').firstChild || {}).textContent || '' : '';
  const b = bars[0];
  const first = view.querySelector('.card');
  const t = b && b.querySelector('input.toggle');
  const kids = b ? Array.from(b.children).map((k) => k.className) : [];
  const r = b && b.getBoundingClientRect(), tr = t && t.getBoundingClientRect();
  const masters = Array.from(view.querySelectorAll('input[type=checkbox]')).filter((x) => {
    // (1.5.0) a submodule's card on its parent's page has its own switch: that is the submodule's, not another master
    // (its aria-label or its title, each on its own: "Wi-Fi sniffer on/off" with the title "Wi-Fi sniffer: off")
    const ls = [x.getAttribute('aria-label') || '', x.title || ''].map((v) => v.trim());
    const l = ls.join(' ');
    return !(b && b.contains(x)) && !x.closest('.sub-card') && (ls.some((v) => / on or off$/.test(v) || / on\/off$/.test(v) || /^[^:]+: (on|off)$/.test(v) && !!name.trim() && v.startsWith(name.trim())) || x.closest('h2 .right')) &&
      !/second led|led2|link led/i.test(l) && !x.closest('.ent-card, .item, .lr-key, .grid .card .ent-head');
  }).map((x) => x.getAttribute('aria-label') || x.outerHTML.slice(0, 80));
  const banners = Array.from(view.querySelectorAll('.banner')).map((x) => x.textContent).filter((x) => / is off\./.test(x));
  return {n: bars.length, first: !!b && first === b, kids, name: b ? b.querySelector('.ent-name').textContent : '',
    sub: b ? b.querySelector('.ent-sub').textContent : '', icon: !!(b && b.querySelector('.ent-icon svg')),
    toggle: !!t, last: !!t && b.lastElementChild === t, disabled: !!t && t.disabled, checked: !!t && t.checked,
    inside: !!(r && tr && tr.right <= r.right + 1 && tr.left >= r.left && r.right <= innerWidth + 1 && r.left >= 0), masters, banners, title: name};
}

async function onePage(b, port, state, mod, vw) {
  const W = state + ' ' + vw + ' #/m/' + mod.id + ': ';
  const c = await b.newContext({viewport: vw === 'phone' ? {width: 390, height: 844} : {width: 1280, height: 860}});
  const p = await c.newPage();
  const errors = [], posts = [];
  p.on('pageerror', (e) => errors.push(String(e).slice(0, 300)));
  p.on('request', (r) => { if (r.method() === 'POST') posts.push([r.url().replace(/^.*\/api/, ''), r.postData() || '']); });
  try {
    await p.goto('http://127.0.0.1:' + port + '/#/m/' + mod.id);
    await p.waitForSelector('#view .mod-switch', {timeout: 12000}).catch(() => {});
    await p.waitForTimeout(700);
    const L = await p.evaluate(layout);
    ok(L.n === 1, W + L.n + ' switch bars, not one');
    if (L.n !== 1) return;
    ok(L.first, W + 'the switch bar is not the first card of the page');
    ok(L.kids.length === 4 && /ent-icon/.test(L.kids[0]) && /spacer/.test(L.kids[2]) && /toggle/.test(L.kids[3]), W + 'the bar\'s parts: ' + L.kids.join(' | '));
    ok(L.icon && L.toggle && L.last, W + 'the bar has no icon or no toggle at its end');
    ok(L.inside, W + 'the toggle is outside the bar or the bar outside the window');
    const on = mod.on;
    ok(L.name === mod.name + (on ? ' is on' : ' is off'), W + 'the bar says "' + L.name + '"');
    ok(L.checked === on, W + 'the toggle shows ' + L.checked + ', the module is ' + on);
    ok(!L.masters.length, W + 'another master toggle: ' + L.masters.join(', '));
    ok(!L.banners.length, W + 'an "is off" banner: ' + L.banners.join(' / ').slice(0, 160));
    const needsPins = !on && (mod.id === 'ir' || mod.id === 'rf433');
    if (needsPins) {
      ok(L.disabled, W + 'off without pins, the toggle is not disabled');
      const why = state === 'slzb' ? /^The SLZB-06Mg26U has no free GPIO header: set the pins/ : /^Set the pins below first/;
      ok(why.test(L.sub), W + 'off without pins, the bar says "' + L.sub + '"');
      ok(await p.evaluate(() => document.querySelector('.mod-switch').classList.contains('mod-blocked')), W + 'no mod-blocked state');
    } else if (mod.parentOff) {
      // (1.5.0) a submodule of a module that is off: the switch is disabled, the bar says why and links to it
      ok(L.disabled, W + 'its parent is off, the toggle is not disabled');
      ok(/^It runs on .+, which is off: switch that on first/.test(L.sub), W + 'its parent is off, the bar says "' + L.sub + '"');
      return;
    } else {
      ok(!L.disabled, W + 'the toggle is disabled');
      ok(on ? /^Switch it off to stop it completely/.test(L.sub) : /^Off: it does not run/.test(L.sub), W + 'the bar\'s line: "' + L.sub + '"');
    }
    if (vw === 'phone') return;

    // the toggle calls the module's own endpoint, and the gateway (the mock) has it
    if (needsPins) {
      // type the pins: the toggle comes alive
      const pins = mod.id === 'ir' ? {'Send GPIO': '4'} : {SCK: '12', MISO: '13', MOSI: '11', CSN: '10', GDO0: '9'};
      for (const [lbl, v] of Object.entries(pins)) {
        const inp = p.locator('#view .field', {has: p.locator('.lbl, span', {hasText: new RegExp('^' + lbl + '$')})}).locator('input').first();
        await inp.fill(v);
      }
      await p.waitForTimeout(100);
      const L2 = await p.evaluate(layout);
      ok(!L2.disabled && /^Off: it does not run/.test(L2.sub), W + 'pins typed, the toggle is still disabled: "' + L2.sub + '"');
      if (L2.disabled) return;
    }
    const n0 = posts.length;
    await p.locator('#view .mod-switch input.toggle').click();
    await p.waitForTimeout(900);
    const mine = posts.slice(n0);
    const own = OWN.includes(mod.id);
    const hit = mine.find(([u]) => u === '/m/' + mod.id + (own ? '/settings' : '/enabled'));
    ok(!!hit, W + 'the toggle posted ' + JSON.stringify(mine) + ', not /m/' + mod.id + (own ? '/settings' : '/enabled'));
    ok(!mine.some(([u]) => u === '/m/' + mod.id + (own ? '/enabled' : '/settings')), W + 'the toggle used the other endpoint too');
    if (hit) {
      const body = JSON.parse(hit[1] || '{}');
      ok(body.enabled === !on, W + 'it sent enabled ' + body.enabled);
      if (own && mod.id === 'ir' && needsPins) ok(body.send_pin === 4, W + 'the typed pin was not sent with the switch: ' + hit[1]);
      if (own && mod.id === 'rf433' && needsPins) ok(body.sck === 12 && body.gdo0 === 9, W + 'the typed pins were not sent with the switch: ' + hit[1]);
    }
    const now = (await api(port, '/modules')).modules.find((m) => m.id === mod.id) || {};
    ok(now.enabled === !on, W + 'the gateway has ' + mod.id + ' ' + now.enabled + ' after the toggle');
    if (mod.id !== 'yeelock') {   // (yeelock off restarts: the page waits for the gateway)
      await p.waitForSelector('#view .mod-switch', {timeout: 8000}).catch(() => {});
      await p.waitForTimeout(500);
      const L3 = await p.evaluate(layout);
      ok(L3.n === 1 && L3.name === mod.name + (!on ? ' is on' : ' is off') && L3.checked === !on, W + 'after the toggle the bar says "' + L3.name + '" (' + L3.n + ' bars)');
      // and back
      if (L3.n === 1 && !L3.disabled) {
        const n1 = posts.length;
        await p.locator('#view .mod-switch input.toggle').click();
        await p.waitForTimeout(900);
        ok(posts.slice(n1).some(([u, d]) => u === '/m/' + mod.id + (own ? '/settings' : '/enabled') && JSON.parse(d || '{}').enabled === on), W + 'switching back posted ' + JSON.stringify(posts.slice(n1)));
      }
    }
    // the mock as it was
    await api(port, '/m/' + mod.id + '/enabled', {enabled: on});
    if (needsPins) await api(port, '/m/' + mod.id + '/settings', mod.id === 'ir' ? {enabled: false, send_pin: -1, recv_pin: -1} : {enabled: false, sck: -1, miso: -1, mosi: -1, csn: -1, gdo0: -1});
  } catch (e) {
    ok(false, W + 'threw ' + String(e).slice(0, 300));
  } finally {
    ok(!errors.length, W + 'page errors: ' + errors.join(' | '));
    await c.close();
  }
}

(async () => {
  const b = await chromium.launch();
  try {
    for (const [state, port] of Object.entries(cfg.ports)) {
      const mods = (await api(port, '/modules')).modules;
      out.said.push(state + ': ' + mods.map((m) => m.id + (m.enabled ? '' : ' (off)')).join(', '));
      for (const id of PAGES.concat(state === 'slzb' ? ['efr32radio'] : [])) ok(mods.some((m) => m.id === id), state + ': no module page ' + id + ' to check');
      for (const m of mods) {
        for (const vw of ['desktop', 'phone']) {
          await onePage(b, port, state, {id: m.id, name: m.name, on: m.enabled !== false,
            parentOff: !!m.parent && m.enabled === false && !(mods.find((x) => x.id === m.parent) || {}).enabled}, vw);
        }
      }
    }
  } finally {
    await b.close();
    console.log(JSON.stringify(out));
  }
})();
