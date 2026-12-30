// The page half of test/review5961_reboot_reload.py: System -> Reboot, the gateway gone for a moment (its /api/session
// fails), then back: the page must reload by itself. Prints {bad, checked}.
const { chromium } = require('playwright');
const cfg = JSON.parse(process.env.H_CFG);
const out = {bad: [], checked: 0};
const ok = (cond, what) => { out.checked++; if (!cond) out.bad.push(what); return cond; };
(async () => {
  const b = await chromium.launch();
  const p = await (await b.newContext({viewport: {width: 1440, height: 1000}})).newPage();
  let down = false, loads = 0;
  p.on('load', () => { loads++; });
  await p.route('**/api/system/reboot', (r) => { down = true; setTimeout(() => { down = false; }, 5000); r.fulfill({status: 200, contentType: 'application/json', body: '{"ok":true}'}); });
  await p.route('**/api/session**', (r) => down ? r.abort('connectionrefused') : r.continue());
  p.on('dialog', (d) => d.accept());
  await p.goto(cfg.base + '/#/system', {waitUntil: 'load'});
  await p.waitForFunction(() => [...document.querySelectorAll('button')].some((x) => /^\s*Reboot\s*$/.test(x.textContent)), null, {timeout: 15000});
  const before = loads;
  await p.evaluate(() => [...document.querySelectorAll('button')].find((x) => /^\s*Reboot\s*$/.test(x.textContent)).click());
  // the confirmation sheet: its button "Reboot"
  await new Promise((r) => setTimeout(r, 600));
  await p.evaluate(() => { const bs = [...document.querySelectorAll('.sheet button, .modal button, dialog button, [role=dialog] button')]; const x = bs.find((e) => /Reboot/.test(e.textContent)); if (x) x.click(); });
  await new Promise((r) => setTimeout(r, 1500));
  ok(/Restarting/.test(await p.evaluate(() => document.body.innerText)), 'the page says the gateway restarts');
  const end = Date.now() + 25000;
  while (Date.now() < end && loads === before) await new Promise((r) => setTimeout(r, 250));
  ok(loads > before, 'the page reloaded by itself once the gateway was back');
  // (5.96.1) signed in from ZIGMon before: back to ZIGMon to be signed in again, with the page it showed
  await p.route('https://zig.example/**', (r) => r.fulfill({status: 200, contentType: 'text/html', body: '<p>zigmon</p>'}));
  await p.waitForFunction(() => [...document.querySelectorAll('button')].some((x) => /^\s*Reboot\s*$/.test(x.textContent)), null, {timeout: 15000});
  await p.evaluate(() => sessionStorage.setItem('zgw_sso_back', 'https://zig.example/#esp-sso=0123456789ab'));
  await p.evaluate(() => [...document.querySelectorAll('button')].find((x) => /^\s*Reboot\s*$/.test(x.textContent)).click());
  await new Promise((r) => setTimeout(r, 600));
  await p.evaluate(() => { const bs = [...document.querySelectorAll('.sheet button, .modal button, dialog button, [role=dialog] button')]; const x = bs.find((e) => /Reboot/.test(e.textContent)); if (x) x.click(); });
  await p.waitForURL(/^https:\/\/zig\.example\//, {timeout: 25000}).catch(() => {});
  ok(/^https:\/\/zig\.example\/#esp-sso=0123456789ab&to=%2Fsystem$/.test(p.url()), 'to ZIGMon to be signed in again: ' + p.url());
  await b.close();
  console.log(JSON.stringify(out));
})().catch((e) => { out.bad.push(String(e).slice(0, 400)); console.log(JSON.stringify(out)); process.exit(0); });
