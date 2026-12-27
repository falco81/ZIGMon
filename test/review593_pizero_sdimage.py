#!/usr/bin/env python3
"""(5.93) The Raspberry Pi SD card image ZIGMon names to the desktop app (GET /api/notifier/pi-image): the .img.gz of
the newest GitHub release that has one, its size and its SHA-256 from the .sha256 beside it; a release without a hash
or with an image off github.com is not offered; a failure is said and asked again later. GitHub is faked here
(_online_get); the route list and the CI that attaches the image are checked in their sources."""
import json
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent
sys.argv = ['zigmon']
sys.path.insert(0, str(HERE))
import zigmon                                               # noqa: E402

bad = []


def check(ok, what):
    print(('ok    ' if ok else 'FAIL  ') + what)
    if not ok:
        bad.append(what)


SHA = 'ab' * 32
RELS = [
    {'tag_name': 'v5.94.0', 'draft': True, 'assets': [{'name': 'zigmon-gw-pi-1.15.0.img.gz', 'browser_download_url': 'https://github.com/o/r/a.img.gz'}]},
    {'tag_name': 'v5.93.1', 'assets': [{'name': 'zigmon-5.93.1.tar.gz', 'browser_download_url': 'https://github.com/o/r/z.tgz'}]},
    {'tag_name': 'v5.93.0', 'assets': [
        {'name': 'zigmon-gw-pi-1.14.0.img.gz', 'size': 812345678, 'browser_download_url': 'https://github.com/o/r/releases/download/v5.93.0/zigmon-gw-pi-1.14.0.img.gz'},
        {'name': 'zigmon-gw-pi-1.14.0.img.gz.sha256', 'browser_download_url': 'https://github.com/o/r/releases/download/v5.93.0/zigmon-gw-pi-1.14.0.img.gz.sha256'}]}]
asked = []


def fake(url, limit=0, accept='', **k):
    asked.append(url)
    if url.startswith('https://api.github.com/repos/'):
        return json.dumps(RELS).encode(), 'application/json', url
    if url.endswith('.sha256'):
        return ('%s  zigmon-gw-pi-1.14.0.img.gz\n' % SHA).encode(), 'text/plain', url
    raise ValueError('not asked for: ' + url)


zigmon._online_get = fake
zigmon.CONFIG['upgrade_url'] = 'https://github.com/o/r/tree/main/release'
d = zigmon.Daemon.__new__(zigmon.Daemon)
got = zigmon.Daemon.notifier_pi_image(d)
check(got.get('ok') and got['version'] == '1.14.0' and got['sha256'] == SHA and got['size'] == 812345678
      and got['url'].endswith('/v5.93.0/zigmon-gw-pi-1.14.0.img.gz') and got['release'] == 'v5.93.0',
      'the newest release with an image, not a draft: %r' % got)
check(asked[0] == 'https://api.github.com/repos/o/r/releases?per_page=15', 'the repository from the upgrade address: %r' % asked[:1])
n = len(asked)
zigmon.Daemon.notifier_pi_image(d)
check(len(asked) == n, 'kept 10 minutes')

d2 = zigmon.Daemon.__new__(zigmon.Daemon)
RELS[2]['assets'] = RELS[2]['assets'][:1]
check(zigmon.Daemon.notifier_pi_image(d2).get('ok') is False, 'no SHA-256 beside it: not offered')
d3 = zigmon.Daemon.__new__(zigmon.Daemon)
RELS[2]['assets'] = [{'name': 'zigmon-gw-pi-1.14.0.img.gz', 'browser_download_url': 'https://evil.example/x.img.gz'}]
check(zigmon.Daemon.notifier_pi_image(d3).get('ok') is False, 'an image off github.com: not offered')


def down(url, **k):
    raise OSError('network down')


zigmon._online_get = down
d4 = zigmon.Daemon.__new__(zigmon.Daemon)
r4 = zigmon.Daemon.notifier_pi_image(d4)
check(r4.get('ok') is False and 'GitHub did not answer' in r4.get('error', ''), 'a failure said: %r' % r4)

src = (HERE / 'zigmon.py').read_text()
check("'audio', 'audio/do', 'audio/live', 'pi-image')" in src and "if which == 'pi-image':" in src, 'the desktop app\'s road')
ci = (HERE / '.github' / 'workflows' / 'pi-image.yml').read_text()
check('gzip -6 > "dist/zigmon-gw-pi-$ver.img.gz"' in ci and 'types: [published]' in ci and 'gh release upload "$TAG"' in ci
      and 'contents: write' in ci.split('attach:')[1], 'the CI makes the .img.gz and attaches it to a published release')
page = (HERE / 'web' / 'index.php').read_text()
check("open.href = 'zigmon-notifier://sdcard';" in page, 'the Devices page opens the writer in the desktop app')
print()
if bad:
    print('%d failed' % len(bad))
    sys.exit(1)
print('all good')
