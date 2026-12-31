// The page half of test/r1bug_sd_upload_gwpage.py: the System page's microSD file manager (webmock "core2"): two
// files uploaded at once, the first refused for its name (":"), the second uploaded - the toast names the one that
// went onto the card (it named the first file chosen). Prints {bad, checked}.
const { chromium } = require('playwright');
const cfg = JSON.parse(process.env.H_CFG);
const out = {bad: [], checked: 0};
const ok = (cond, what) => { out.checked++; if (!cond) out.bad.push(what); return cond; };
(async () => {
  const b = await chromium.launch();
  const p = await (await b.newContext({viewport: {width: 1280, height: 900}})).newPage();
  const errors = [];
  p.on('pageerror', (e) => errors.push(String(e).slice(0, 300)));
  p.setDefaultTimeout(20000);
  try {
    await p.goto(cfg.base + '/', {waitUntil: 'domcontentloaded'});
    await p.evaluate(() => { location.hash = '#/system'; });
    await p.waitForSelector('.sd-fm .sd-row', {timeout: 20000});
    await p.waitForFunction(() => { const b = document.querySelector('button[data-act="sd-upload"]'); return b && !b.disabled; });
    const toasts = [];
    await p.exposeFunction('noteToast', (t) => toasts.push(t));
    await p.evaluate(() => {
      const t = document.querySelector('#toast');
      new MutationObserver(() => window.noteToast(t.innerText)).observe(t, {childList: true, subtree: true, characterData: true});
    });
    await p.setInputFiles('.sd-fm input[type="file"]', [
      {name: 'bad:name.txt', mimeType: 'text/plain', buffer: Buffer.from('nope')},
      {name: 'good-r1.txt', mimeType: 'text/plain', buffer: Buffer.from('hello card')},
    ]);
    await p.waitForFunction(() => /is on the card|files are on the card/.test((document.querySelector('#toast') || {}).innerText || ''), null, {timeout: 20000});
    const last = await p.evaluate(() => document.querySelector('#toast').innerText);
    ok(/good-r1\.txt is on the card/.test(last), 'the toast names the file uploaded: ' + JSON.stringify(last));
    ok(!/bad:name/.test(last), 'the toast does not name the refused file: ' + JSON.stringify(last));
    ok(toasts.some((t) => /bad:name\.txt: a name the card does not take/.test(t)), 'the refused name said: ' + JSON.stringify(toasts));
    await p.waitForSelector('.sd-row[data-name="good-r1.txt"]', {timeout: 10000});
    ok(true, 'the uploaded file listed');
  } catch (e) {
    ok(false, 'the page: ' + String(e).slice(0, 400));
  }
  ok(!errors.length, 'page errors: ' + errors.join(' | '));
  await b.close();
  console.log(JSON.stringify(out));
})();
