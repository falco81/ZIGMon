// The page half of test/review560_fw_github.py: Settings → Devices → Firmware, its two GitHub buttons -
// Get latest from GitHub (the built-in entry appears with its "from GitHub, signed" tag) and Download
// source for Arduino IDE (a download named ZigmonGateway.zip) - at a desktop's width and a phone's, with
// screenshots into cfg.shots. Prints one JSON line: {bad: [...], said: [...], checked: n}.
const { chromium } = require('playwright');
const fs = require('fs');
const cfg = JSON.parse(process.env.H_CFG);
const wait = ms => new Promise(r => setTimeout(r, ms));
const out = {bad: [], said: [], checked: 0};
const ok = (cond, what) => { out.checked++; if (!cond) out.bad.push(what); return cond; };
fs.mkdirSync(cfg.shots, {recursive: true});
(async () => {
  const b = await chromium.launch();
  for (const vw of [[1440, 1200, 'desktop'], [390, 1400, 'phone']]) {
    const ctx = await b.newContext({viewport: {width: vw[0], height: vw[1]}, colorScheme: 'dark', acceptDownloads: true});
    const p = await ctx.newPage();
    const errors = [];
    p.on('pageerror', e => errors.push(String(e).slice(0, 300)));
    p.setDefaultTimeout(30000);
    const W = vw[2] + ': ';
    await p.goto(cfg.base + '/');
    await p.evaluate(async () => fetch('?api=login', {method: 'POST', credentials: 'same-origin',
      headers: {'Content-Type': 'application/json'}, body: JSON.stringify({name: 'owner', password: 'owner pass 12'})}));
    await p.goto(cfg.base + '/');
    await p.waitForFunction(() => window.STATE && STATE.status, null, {timeout: 20000});
    await p.evaluate(() => { showTab('control'); showControlSection('dev-devices'); });
    await p.waitForSelector('#esp-fw-host .espfw .espfw-gh', {timeout: 20000});
    const unstick = () => p.evaluate(() => Array.from(document.querySelectorAll('body *')).forEach(x => {
      const c = getComputedStyle(x).position;
      if ((c === 'sticky' || c === 'fixed') && !x.closest('#zmodal') && x.id !== 'toast') x.style.position = 'static';
    }));
    await unstick();
    const row = await p.evaluate(() => {
      const r = document.querySelector('#esp-fw-host .espfw-gh');
      const btns = Array.from(r.querySelectorAll('button')).map(x => x.textContent.trim());
      const card = document.querySelector('#esp-fw-host .espfw');
      const drop = card.querySelector('.espfw-drop');
      return {btns, text: r.textContent, order: drop ? !!(r.compareDocumentPosition(drop) & Node.DOCUMENT_POSITION_FOLLOWING) : false,
              settings: Array.from(card.querySelectorAll('.espfw-set-t b')).map(x => x.textContent), overflow: document.documentElement.scrollWidth > window.innerWidth + 1};
    });
    ok(row.btns.indexOf('Get latest from GitHub') >= 0 && row.btns.indexOf('Download source for Arduino IDE') >= 0, W + 'the buttons: ' + row.btns);
    ok(row.order, W + 'the GitHub row is not above the drop zone');
    ok(row.settings.indexOf('Look on GitHub every day') >= 0 && row.settings.indexOf('Automatic updates') >= 0, W + 'the settings: ' + row.settings);
    ok(!row.overflow, W + 'the page scrolls sideways');
    if (vw[2] === 'desktop') {
      // Get latest: the built-in entry with its tag
      await p.click('#esp-fw-host .espfw-gh-get');
      let tag = null;
      for (let i = 0; i < 80 && !tag; i++) {
        await wait(250);
        tag = await p.evaluate(() => { const t = Array.from(document.querySelectorAll('#esp-fw-host .espfw-tr')).filter(r => r.querySelector('.espfw-gh-tag'))[0];
          return t ? t.querySelector('.espfw-v b').textContent + ' ' + t.querySelector('.espfw-chip').textContent + ' ' + t.querySelector('.espfw-gh-tag').textContent : null; });
      }
      ok(tag && /1\.0\.8 esp32s3 from GitHub, signed|1\.0\.8 esp32c3 from GitHub, signed/.test(tag), W + 'the built-in entry: ' + tag);
      const said = await p.evaluate(() => document.querySelector('#esp-fw-host .espfw-gh-t').textContent);
      ok(/Last fetched .*firmware 1\.0\.8, signed by zigmon-release-test/.test(said), W + 'the row after: ' + said);
      // (5.94.3) a progress dialog, a line per file, each ending new or already here - not a long message
      await p.waitForFunction(() => { const b = document.querySelector('#zmodal-body.espfw-gh-dlg');
        return b && !/Fetching \d+ of/.test(b.textContent) && /Done|Failed/.test(b.textContent); }, null, {timeout: 30000}).catch(() => {});
      const dlg = await p.evaluate(() => {
        const b = document.querySelector('#zmodal-body.espfw-gh-dlg');
        return b ? {lines: Array.from(b.querySelectorAll('.espfw-gh-it')).map((x) => x.dataset.key + ':' + x.querySelector('.espfw-st').textContent),
                    head: b.querySelector('.espfw-item .espfw-st').textContent} : null;
      });
      ok(dlg && dlg.head === 'Done' && dlg.lines.some((l) => /^fw:esp32s3:generic:(New|Already here)$/.test(l))
         && dlg.lines.some((l) => /^files:/.test(l)) && dlg.lines.some((l) => /^sd:/.test(l)),
         W + '(5.94.3) Get latest shows its progress, file by file: ' + JSON.stringify(dlg));
      await p.screenshot({path: cfg.shots + '/' + vw[2] + '-github-progress.png'});
      const noBar = await p.evaluate(() => { const h = document.querySelector('#zmodal-body.espfw-gh-dlg > .espfw-item');
        return h && !h.querySelector('.espfw-bar') && /already here|new/.test(h.textContent); });
      ok(noBar, W + '(5.94.3) once done, the head says what came of it, no bar left');
      await p.evaluate(() => closeZModal());
      // (5.94.3) its card among the updates' on the section, cleared with its own Clear
      await p.waitForSelector('#esp-fw-host .espfw-gh-card', {timeout: 8000}).catch(() => {});
      const card = await p.evaluate(() => { const c = document.querySelector('#esp-fw-host .espfw-gh-card');
        return c ? {lines: c.querySelectorAll('.espfw-gh-it').length, clear: !!c.querySelector('.espfw-clear')} : null; });
      ok(card && card.lines >= 3 && card.clear, W + '(5.94.3) the Get latest card on the section: ' + JSON.stringify(card));
      if (card) {
        await p.click('#esp-fw-host .espfw-gh-card .espfw-clear');
        await p.waitForFunction(() => !document.querySelector('#esp-fw-host .espfw-gh-card'), null, {timeout: 8000}).catch(() => {});
        ok(await p.evaluate(() => !document.querySelector('#esp-fw-host .espfw-gh-card')), W + '(5.94.3) Clear took the card away');
      }
      // (5.94.3) Downloads from: ZIGMon by default; GitHub sends the browser to the release's own file
      const from = await p.evaluate(() => Array.from(document.querySelectorAll('#esp-fw-host .espfw-dlfrom-b')).map((b) => b.dataset.from + (b.classList.contains('on') ? '*' : '')).join());
      ok(from === 'zigmon*,github', W + '(5.94.3) Downloads from: ' + from);
      await p.click('#esp-fw-host .espfw-dlfrom-b[data-from=github]');
      const went = await p.evaluate(async () => {
        const real = HTMLAnchorElement.prototype.click; let to = '';
        HTMLAnchorElement.prototype.click = function () { to = this.href; };
        document.querySelector('#esp-fw-host .espfw-gh-src').click();
        await new Promise((r) => setTimeout(r, 1500));
        HTMLAnchorElement.prototype.click = real;
        return to;
      });
      ok(/\/esp32\/dist\/ZigmonGateway-1\.0\.8\.zip$|\/ZigmonGateway[^/]*\.zip$/.test(went), W + '(5.94.3) the source from GitHub: ' + went);
      await p.click('#esp-fw-host .espfw-dlfrom-b[data-from=zigmon]');
    }
    // Download source: a file named ZigmonGateway.zip, the size of the signed zip
    const [dl] = await Promise.all([p.waitForEvent('download', {timeout: 60000}), p.click('#esp-fw-host .espfw-gh-src')]);
    ok(dl.suggestedFilename() === 'ZigmonGateway.zip', W + 'the download is named ' + dl.suggestedFilename());
    const path = cfg.shots + '/' + vw[2] + '-ZigmonGateway.zip';
    await dl.saveAs(path);
    ok(fs.statSync(path).size === cfg.zip, W + 'the zip is ' + fs.statSync(path).size + ' bytes, not ' + cfg.zip);
    fs.unlinkSync(path);
    await p.mouse.move(0, 0);
    await wait(600);
    const e = await p.$('#esp-fw-host .espfw');
    await e.scrollIntoViewIfNeeded();
    await e.screenshot({path: cfg.shots + '/' + vw[2] + '-firmware-card.png'});
    const gh = await p.$('#esp-fw-host .espfw-gh');
    await gh.screenshot({path: cfg.shots + '/' + vw[2] + '-github-row.png'});
    ok(!errors.length, W + 'page errors: ' + errors.join(' | '));
    await ctx.close();
  }
  await b.close();
  console.log(JSON.stringify(out));
})().catch(e => { out.bad.push('the script: ' + String(e).slice(0, 400)); console.log(JSON.stringify(out)); process.exit(0); });
