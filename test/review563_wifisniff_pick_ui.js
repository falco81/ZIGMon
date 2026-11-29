// The page half of test/review563_wifisniff_pick_ui.py: the Wi-Fi sniffer's tracked-devices picker, the sniffer's
// switches saved and reloaded, a refused save, and every module's generic settings form sending its switches.
// Prints one JSON line: {bad: [...], said: [...], checked: n}.
const { chromium } = require('playwright');
const fs = require('fs');
const cfg = JSON.parse(process.env.H_CFG);
const out = {bad: [], said: [], checked: 0};
const ok = (cond, what) => { out.checked++; if (!cond) out.bad.push(what); return cond; };
const wait = (ms) => new Promise((r) => setTimeout(r, ms));
fs.mkdirSync(cfg.shots, {recursive: true});
const base = (state) => 'http://127.0.0.1:' + cfg.ports[state];

const pickRows = () => Array.from(document.querySelectorAll('#sheet .ws-pick .item.ws-pick-row')).map((r) => ({
  mac: r.dataset.mac, text: r.textContent, rot: r.classList.contains('rot'),
  chip: (r.querySelector('.chip.warn') || {}).textContent || '', badge: (r.querySelector('.badge') || {}).textContent || '',
  buttons: Array.from(r.querySelectorAll('button')).map((b) => b.textContent.trim()),
}));
const trackRows = () => Array.from(document.querySelectorAll('.ws-tracks .ws-track')).map((r) => {
  const i = r.querySelectorAll('input');
  return {name: i[0].value, mac: i[1].value, away: i[2].value};
});
const wide = () => document.documentElement.scrollWidth > innerWidth + 1;
const clickText = (p, sel, t) => p.evaluate(([s, t]) => {
  const b = Array.from(document.querySelectorAll(s)).find((x) => x.textContent.trim() === t);
  if (b) b.click();
  return !!b;
}, [sel, t]);
const switchOf = (p, label) => p.evaluate((l) => {
  const f = Array.from(document.querySelectorAll('#view label.field.switch')).find((x) => x.querySelector('span').textContent === l);
  return f ? f.querySelector('input').checked : null;
}, label);
const setSwitch = (p, label, on) => p.evaluate(([l, on]) => {
  const f = Array.from(document.querySelectorAll('#view label.field.switch')).find((x) => x.querySelector('span').textContent === l);
  const i = f && f.querySelector('input');
  if (i && i.checked !== on) i.click();
  return !!i;
}, [label, on]);
async function toastText(p) {
  // (the caller hid the toast before the click: a toast still showing from before is not the answer)
  await p.waitForFunction(() => { const t = document.querySelector('#toast'); return t && !t.hidden && t.textContent; }, null, {timeout: 8000}).catch(() => {});
  return p.evaluate(() => { const t = document.querySelector('#toast'); return {text: t.textContent, cls: t.className, shown: !t.hidden}; });
}
async function settingsPage(p, state) {
  await p.goto(base(state) + '/#/m/wifisniff/settings');
  await p.waitForSelector('[data-ws-pick]', {timeout: 15000});
  await wait(300);
}

async function picker(b, vw) {
  const ctx = await b.newContext({viewport: {width: vw[0], height: vw[1]}, colorScheme: 'dark'});
  const p = await ctx.newPage();
  const errors = [];
  p.on('pageerror', (e) => errors.push(String(e).slice(0, 300)));
  const W = vw[2] + ': ';
  try {
    await settingsPage(p, 'sniffer');
    ok(await p.evaluate(() => Array.from(document.querySelectorAll('button')).some((x) => x.textContent.trim() === 'Add from heard devices')), W + 'the "Add from heard devices" button');
    ok((await p.evaluate(trackRows)).length === 1, W + 'one tracked device to begin with');
    await p.click('[data-ws-pick]');
    await p.waitForSelector('#sheet .ws-pick .ws-pick-row', {timeout: 8000});
    let r = await p.evaluate(pickRows);
    ok(r.length === 12, W + 'the 12 stations heard listed, got ' + r.length);
    // default: stable addresses first, each group by last seen
    const firstRnd = r.findIndex((x) => x.rot);
    ok(firstRnd === 6 && r.slice(firstRnd).every((x) => x.rot), W + 'the stable addresses first: ' + r.map((x) => x.mac).join(' '));
    ok(r[0].mac === '00:00:5E:00:53:43' && r[5].mac === '00:00:5E:00:53:65', W + 'stable ones by last seen: ' + r.slice(0, 6).map((x) => x.mac).join(' '));
    // randomised: marked, only "Add anyway..."
    for (const x of r) {
      const rnd = /^.[26AE]/i.test(x.mac);
      ok(x.rot === rnd, W + x.mac + ' randomised mark');
      if (rnd) ok(/random — changes, can't be tracked/.test(x.chip) && x.buttons.join() === 'Add anyway...', W + x.mac + ' random chip and Add anyway: ' + x.chip + ' ' + x.buttons);
    }
    // what a row shows: vendor, network, probes, signal, channel, frames, last seen
    const lg = r.find((x) => x.mac === '00:00:5E:00:53:21');
    ok(/Brother/.test(lg.text) && /On "Home Wi-Fi"/.test(lg.text) && /dBm/.test(lg.text) && /ch 6/.test(lg.text) && /frames?/.test(lg.text) && /seen 12 s ago/.test(lg.text), W + 'a row\'s details: ' + lg.text);
    const rpi = r.find((x) => x.mac === '00:00:5E:00:53:54');
    ok(/Not associated/.test(rpi.text) && /Searches for: Workshop/.test(rpi.text) && /seen 10 min ago/.test(rpi.text), W + 'probes shown: ' + rpi.text);
    ok(lg.buttons.join() === 'Add', W + 'a stable station: Add');
    // already tracked: marked, no Add; hidden on request
    const tv = r.find((x) => x.mac === '00:00:5E:00:53:10');
    ok(tv && /tracked: Living-room TV/.test(tv.badge) && !tv.buttons.length, W + 'the tracked TV marked: ' + JSON.stringify(tv));
    await p.evaluate(() => { const c = document.querySelector('#sheet .learn-filter input'); c.click(); });
    r = await p.evaluate(pickRows);
    ok(r.length === 11 && !r.some((x) => x.mac === '00:00:5E:00:53:10'), W + 'hide those already tracked');
    await p.evaluate(() => { const c = document.querySelector('#sheet .learn-filter input'); c.click(); });
    // the filter: by vendor, by network searched for, by address
    await p.fill('#sheet input[type=search]', 'sony');
    r = await p.evaluate(pickRows);
    ok(r.length === 1 && r[0].mac === '00:00:5E:00:53:32', W + 'filter "sony": ' + r.map((x) => x.mac));
    await p.fill('#sheet input[type=search]', 'hotel');
    r = await p.evaluate(pickRows);
    ok(r.length === 1 && r[0].mac === '06:00:5E:00:53:B2', W + 'filter by a probe: ' + r.map((x) => x.mac));
    await p.fill('#sheet input[type=search]', 'zzz');
    ok(/Nothing matches/.test(await p.textContent('#sheet .ws-pick')), W + 'nothing matches');
    await p.fill('#sheet input[type=search]', '');
    // sort by signal
    await p.selectOption('#sheet select', 'rssi');
    r = await p.evaluate(pickRows);
    ok(r[0].mac === '00:00:5E:00:53:43' && r[1].mac === '02:00:5E:00:53:A1', W + 'by signal: ' + r.slice(0, 3).map((x) => x.mac));
    await p.selectOption('#sheet select', 'ago');
    r = await p.evaluate(pickRows);
    ok(r[0].mac === '02:00:5E:00:53:A1', W + 'by last seen: ' + r[0].mac);
    ok(!(await p.evaluate(wide)), W + 'nothing wider than the window (picker)');
    await p.selectOption('#sheet select', 'stable');
    if (vw[2] === 'desktop') {
      // a random one: "Add anyway..." first explains, then adds
      await p.evaluate(() => document.querySelector('#sheet .ws-pick-row[data-mac="0E:00:5E:00:53:D4"] button').click());
      const t = await p.textContent('#sheet .ws-pick-row[data-mac="0E:00:5E:00:53:D4"]');
      ok(/changes/.test(t) && /away/.test(t), W + 'Add anyway explains first: ' + t);
      ok(await p.evaluate(() => !document.querySelector('#sheet').hidden), W + 'the first Add anyway does not add');
    }
    await p.screenshot({path: cfg.shots + '/wifipick-' + vw[2] + '.png'});
    await p.evaluate(() => document.querySelector('#sheet .ws-pick-row[data-mac="0E:00:5E:00:53:D4"]').scrollIntoView({block: 'center'}));
    await p.screenshot({path: cfg.shots + '/wifipick-' + vw[2] + '-random.png'});
    await p.evaluate(() => document.querySelector('#sheet .ws-pick').scrollTop = 0);
    // pick a stable one
    await p.evaluate(() => document.querySelector('#sheet .ws-pick-row[data-mac="00:00:5E:00:53:21"] button').click());
    await wait(200);
    ok(await p.evaluate(() => document.querySelector('#sheet').hidden), W + 'the picker closes on a pick');
    let tr = await p.evaluate(trackRows);
    ok(tr.length === 2 && tr[1].name === 'Brother' && tr[1].mac === '00:00:5E:00:53:21' && tr[1].away === '10', W + 'the row prefilled: ' + JSON.stringify(tr));
    ok(await p.evaluate(() => document.activeElement === document.querySelectorAll('.ws-tracks .ws-track')[1].querySelector('input')), W + 'the name field focused to edit');
    // the picker again: the new row (unsaved) is marked as tracked
    await p.click('[data-ws-pick]');
    await p.waitForSelector('#sheet .ws-pick .ws-pick-row', {timeout: 8000});
    r = await p.evaluate(pickRows);
    ok(/tracked: Brother/.test(r.find((x) => x.mac === '00:00:5E:00:53:21').badge), W + 'the picked one marked tracked');
    if (vw[2] === 'desktop') {
      await p.evaluate(() => document.querySelector('#sheet .ws-pick-row[data-mac="0E:00:5E:00:53:D4"] button').click());
      await p.evaluate(() => document.querySelector('#sheet .ws-pick-row[data-mac="0E:00:5E:00:53:D4"] button').click());
      tr = await p.evaluate(trackRows);
      ok(tr.length === 3 && tr[2].mac === '0E:00:5E:00:53:D4' && tr[2].name === 'Home Wi-Fi', W + 'Add anyway adds it (name from its network): ' + JSON.stringify(tr));
      await p.evaluate(() => document.querySelectorAll('.ws-tracks .ws-track')[2].querySelector('button').click());   // removed again
    } else {
      await p.keyboard.press('Escape');
    }
    await p.evaluate(() => { const i = document.querySelectorAll('.ws-tracks .ws-track')[1].querySelector('input'); i.value = 'Printer'; });
    await p.evaluate(() => { document.querySelector('#toast').hidden = true; });
    await clickText(p, '#view button', 'Save settings');
    const t = await toastText(p);
    ok(t.text === 'Saved', W + 'saved: ' + t.text);
    await p.reload();
    await p.waitForSelector('[data-ws-pick]', {timeout: 15000});
    tr = await p.evaluate(trackRows);
    ok(tr.length === 2 && tr[1].name === 'Printer' && tr[1].mac === '00:00:5E:00:53:21', W + 'after a reload: ' + JSON.stringify(tr));
    await p.screenshot({path: cfg.shots + '/wifipick-' + vw[2] + '-rows.png', fullPage: true});
    ok(!(await p.evaluate(wide)), W + 'nothing wider than the window (settings)');
    // reset for the next width
    await p.evaluate(() => document.querySelectorAll('.ws-tracks .ws-track')[1].querySelector('button').click());
    await p.evaluate(() => { document.querySelector('#toast').hidden = true; });
    await clickText(p, '#view button', 'Save settings');
    await toastText(p);
  } catch (e) {
    ok(false, W + 'threw: ' + String(e).slice(0, 400));
  }
  ok(!errors.length, W + 'page errors: ' + errors.join(' | '));
  await ctx.close();
}

// the sniffer's switches: saved, still on after a reload; a refused save shows its error
async function switches(b) {
  const ctx = await b.newContext({viewport: {width: 1280, height: 900}});
  const p = await ctx.newPage();
  try {
    await settingsPage(p, 'sniffer-alerts');
    for (const l of ['Send station MACs to ZIGMon', 'Presence by Wi-Fi']) ok((await switchOf(p, l)) === false, 'off to begin with: ' + l);
    ok((await switchOf(p, 'Note WPA handshakes')) === true, 'on to begin with: Note WPA handshakes');
    await setSwitch(p, 'Send station MACs to ZIGMon', true);
    await setSwitch(p, 'Presence by Wi-Fi', true);
    await setSwitch(p, 'Note WPA handshakes', false);
    await p.fill('#view input[data-key="fixed_channel"]', '9');
    await p.evaluate(() => { document.querySelector('#toast').hidden = true; });
    await clickText(p, '#view button', 'Save settings');
    ok((await toastText(p)).text === 'Saved', 'switches saved');
    await p.reload();
    await p.waitForSelector('[data-ws-pick]', {timeout: 15000});
    ok((await switchOf(p, 'Send station MACs to ZIGMon')) === true, 'after a reload: Send station MACs to ZIGMon still on');
    ok((await switchOf(p, 'Presence by Wi-Fi')) === true, 'after a reload: Presence by Wi-Fi still on');
    ok((await switchOf(p, 'Note WPA handshakes')) === false, 'after a reload: Note WPA handshakes still off');
    ok((await p.inputValue('#view input[data-key="fixed_channel"]')) === '9', 'after a reload: fixed channel 9');
    // NVS full: the gateway refuses, the page says so
    await p.evaluate(() => fetch('/api/m/wifisniff/x/mock_nvs_full', {method: 'POST', headers: {'Content-Type': 'application/json'}, body: '{"on":true}'}));
    await setSwitch(p, 'Presence by Wi-Fi', false);
    await p.evaluate(() => { document.querySelector('#toast').hidden = true; });
    await clickText(p, '#view button', 'Save settings');
    const t = await toastText(p);
    ok(t.text !== 'Saved' && /could not be stored/.test(t.text) && /crit/.test(t.cls), 'a refused save shows the error: ' + JSON.stringify(t));
    await p.evaluate(() => fetch('/api/m/wifisniff/x/mock_nvs_full', {method: 'POST', headers: {'Content-Type': 'application/json'}, body: '{"on":false}'}));
    await p.reload();
    await p.waitForSelector('[data-ws-pick]', {timeout: 15000});
    ok((await switchOf(p, 'Presence by Wi-Fi')) === true, 'a refused save changed nothing');
  } catch (e) {
    ok(false, 'switches threw: ' + String(e).slice(0, 400));
  }
  await ctx.close();
}

// every module page's settings form: each switch flipped is in the body Save sends (the request is answered here)
async function everyForm(b) {
  let forms = 0, flipped = 0;
  for (const state of Object.keys(cfg.ports)) {
    const ctx = await b.newContext({viewport: {width: 1280, height: 900}});
    const p = await ctx.newPage();
    let sent = null;
    await p.route('**/api/m/*/settings', async (route) => {
      if (route.request().method() !== 'POST') return route.continue();
      sent = JSON.parse(route.request().postData() || '{}');
      await route.fulfill({status: 200, contentType: 'application/json', body: '{"ok":true}'});
    });
    try {
      await p.goto(base(state) + '/#/');
      await p.waitForSelector('#view .card', {timeout: 15000});
      const mods = await p.evaluate(() => fetch('/api/modules').then((r) => r.json()).then((j) => (j.modules || []).map((m) => m.id)));
      for (const id of mods) {
        const d = await p.evaluate((id) => fetch('/api/m/' + id).then((r) => r.json()), id);
        const bools = ((d.schema || {}).settings || []).filter((f) => f.type === 'bool' && f.key !== 'enabled' && f.web !== false);
        if (!bools.length) continue;
        await p.goto(base(state) + '/#/m/' + id + (id === 'wifisniff' ? '/settings' : ''));
        await p.waitForSelector('#view .card', {timeout: 15000});
        await wait(500);
        // the form with "Save settings" that holds switches
        const want = await p.evaluate((bools) => {
          const form = Array.from(document.querySelectorAll('#view form')).find((f) => Array.from(f.querySelectorAll('button')).some((x) => x.textContent.trim() === 'Save settings'));
          if (!form) return null;
          const res = {};
          for (const f of form.querySelectorAll('label.field.switch')) {
            const label = f.querySelector('span').textContent, i = f.querySelector('input');
            const fld = bools.find((x) => x.label === label);
            if (!fld || i.disabled) continue;
            i.click();
            res[fld.key] = i.checked;
          }
          return res;
        }, bools);
        if (!want || !Object.keys(want).length) continue;
        forms++;
        sent = null;
        await clickText(p, '#view form button', 'Save settings');
        for (let k = 0; k < 40 && !sent; k++) await wait(100);
        for (const [k, v] of Object.entries(want)) {
          flipped++;
          ok(sent && sent[k] === v, state + ' ' + id + ': the switch ' + k + ' (' + v + ') is in what Save sends: ' + JSON.stringify(sent));
        }
      }
    } catch (e) {
      ok(false, state + ': threw ' + String(e).slice(0, 300));
    }
    await ctx.close();
  }
  out.said.push(forms + ' settings forms, ' + flipped + ' switches flipped and sent');
  ok(forms >= 4 && flipped >= 12, 'too few forms with switches found: ' + forms + ' / ' + flipped);
}

(async () => {
  const b = await chromium.launch();
  for (const vw of [[1440, 1000, 'desktop'], [390, 860, 'phone']]) await picker(b, vw);
  await switches(b);
  await everyForm(b);
  await b.close();
  console.log(JSON.stringify(out));
})();
