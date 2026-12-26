// The page half of test/review593_pizero_sd_ui.py: Settings -> Devices -> Raspberry Pi SD card, at a desktop's width
// and a phone's. Prints one JSON line: {bad, said, checked, files}.
const { chromium } = require('playwright');
const fs = require('fs');
const cfg = JSON.parse(process.env.H_CFG);
const shots = process.env.H_SHOTS || '';
const wait = ms => new Promise(r => setTimeout(r, ms));
const out = {bad: [], said: [], checked: 0, files: [], sent: []};
const ok = (cond, what) => { out.checked++; if (!cond) out.bad.push(what); return cond; };
let b = null;
(async () => {
  b = await chromium.launch();
  for (const vw of [[1440, 900, 'desktop'], [390, 844, 'phone']]) {
    const ctx = await b.newContext({viewport: {width: vw[0], height: vw[1]}, colorScheme: 'dark', deviceScaleFactor: 2,
                                    timezoneId: 'Europe/Prague', acceptDownloads: true});
    const p = await ctx.newPage();
    const V = vw[2] + ': ';
    const errors = [];
    p.on('pageerror', e => errors.push(String(e.stack || e).slice(0, 500)));
    p.on('request', r => { const d = r.postData(); if (d) out.sent.push(d); out.sent.push(r.url()); });
    p.setDefaultTimeout(15000);
    await p.goto(cfg.base + '/');
    await p.evaluate(async () => fetch('?api=login', {method: 'POST', credentials: 'same-origin',
      headers: {'Content-Type': 'application/json'}, body: JSON.stringify({name: 'owner', password: 'owner pass 12'})}));
    await p.goto(cfg.base + '/?r=1');
    await p.waitForFunction(() => window.STATE && STATE.status, null, {timeout: 20000});
    await p.evaluate(() => { showTab('control'); showControlSection('dev-devices'); });
    await p.waitForFunction(() => { const x = document.getElementById('esp-pisd'); return x && !x.hidden; }, null, {timeout: 20000});
    ok((await p.textContent('#esp-pisd')).includes('Raspberry Pi SD card'), V + 'the button');
    await p.click('#esp-pisd');
    await p.waitForSelector('#zmodal:not([hidden])');
    const go = 'xpath=//div[@id="zmodal-foot"]//button[contains(., "Download zigmon-gw.txt")]';
    ok(await p.isDisabled(go), V + 'Download not disabled before the Wi-Fi is filled');
    const tz = await p.evaluate(() => Array.from(document.querySelectorAll('#zmodal-body input')).map(i => i.value).filter(Boolean));
    ok(tz.includes('Europe/Prague'), V + 'the time zone from this computer: ' + JSON.stringify(tz));
    if (shots && vw[2] === 'desktop') await p.screenshot({path: shots + '/pisd-empty-desktop.png'});
    const lab = async (words) => p.locator('#zmodal-body .set-item', {hasText: words}).first().locator('input, textarea, select').first();
    await (await lab('Network name')).fill('Home Net');
    await (await lab('Password')).fill('short');
    ok(await p.isDisabled(go), V + 'a 5-character password taken');
    const pwSays = await p.locator('#zmodal-body .set-item', {hasText: 'Password'}).first().locator('.says').textContent();
    ok(/8-63/.test(pwSays), V + 'the password says: ' + pwSays);
    await (await lab('Password')).fill('correct horse 1');
    ok(!(await p.isDisabled(go)), V + 'Download still disabled with the Wi-Fi filled');
    await (await lab('Hostname')).fill('Zigmon Obývák_1');
    const host = await (await lab('Hostname')).inputValue();
    ok(host === 'zigmon-obvk-1', V + 'the hostname as typed: ' + host);
    await (await lab('Name shown')).fill('Obývák Pi');
    await (await lab('Country')).fill('cz');
    ok((await (await lab('Country')).inputValue()) === 'CZ', V + 'the country not upper case');
    // SSH: off hides its fields; on asks for a way in; password or root login shows the warning
    ok(await p.locator('#pisd-ssh-more').isHidden(), V + 'the SSH fields shown while off');
    await (await lab('Remote login')).selectOption('on');
    ok(await p.locator('#pisd-ssh-more').isVisible(), V + 'the SSH fields hidden while on');
    await (await lab('User')).fill('admin');
    ok(await p.isDisabled(go), V + 'SSH on with no key and no password login taken');
    await (await lab('Public key')).fill('-----BEGIN OPENSSH PRIVATE KEY-----');
    ok(await p.isDisabled(go), V + 'a private key taken');
    await (await lab('Public key')).fill(cfg.key);
    ok(!(await p.isDisabled(go)), V + 'a good key refused');
    ok(await p.locator('#pisd-ssh-warn').isHidden(), V + 'the warning without password/root login');
    await (await lab('Root login')).selectOption('yes');
    ok(await p.locator('#pisd-ssh-warn').isVisible(), V + 'no warning for root login');
    await (await lab('Admin password')).fill('admin pass 12');
    // the passwords' Show
    const eye = p.locator('#zmodal-body .set-item', {hasText: 'Admin password'}).first().locator('.pisd-eye');
    await eye.click();
    ok((await (await lab('Admin password')).getAttribute('type')) === 'text' && (await eye.textContent()) === 'Hide', V + 'Show');
    // nothing cut short, nothing wider than the window
    const lay = await p.evaluate(() => {
      const bad = [];
      document.querySelectorAll('#zmodal-box *').forEach(e => {
        if (!e.getClientRects().length) return;
        const cs = getComputedStyle(e);
        if (cs.textOverflow === 'ellipsis' && !/^(INPUT|SELECT|TEXTAREA)$/.test(e.tagName)) bad.push('ellipsis ' + e.className);
      });
      const box = document.getElementById('zmodal-box').getBoundingClientRect();
      return {bad, wide: document.documentElement.scrollWidth > window.innerWidth + 1, boxw: box.width, iw: window.innerWidth};
    });
    ok(!lay.bad.length && !lay.wide && lay.boxw <= lay.iw + 1, V + 'the layout: ' + JSON.stringify(lay));
    if (shots) await p.screenshot({path: shots + '/pisd-filled-' + vw[2] + '.png', fullPage: false});
    const [dl] = await Promise.all([p.waitForEvent('download'), p.click(go)]);
    ok(dl.suggestedFilename() === 'zigmon-gw.txt', V + 'the file name: ' + dl.suggestedFilename());
    const path = cfg.dir + '/zigmon-gw-' + vw[2] + '.txt';
    await dl.saveAs(path);
    out.files.push(path);
    ok(!errors.length, V + 'page errors: ' + errors.join(' | '));
    await ctx.close();
  }
  await b.close();
  console.log(JSON.stringify(out));
})().catch(async e => { out.bad.push('the script: ' + (e.stack || e)); try { if (b) await b.close(); } catch (x) {} console.log(JSON.stringify(out)); });
