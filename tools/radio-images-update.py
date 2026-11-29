#!/usr/bin/env python3
"""(radio modes, esp32/PROTOCOL.md 14.8) The weekly check for newer EFR32MG26 radio images of the SMLIGHT SLZB-06Mg26:
the community builds of darkxst/silabs-firmware-builder (branch SiSDK, manifests/smlight/slzb06Mg26_*.yaml) for the
gateway's third-party modes. Used by .github/workflows/radio-images.yml and runnable by hand:

    tools/radio-images-update.py fetch-release --out DIR
          the newest release of the builder that carries an image of each mode (slzb06Mg26_zigbee_ncp_*_sw_flow_115200,
          slzb06Mg26_zigbee_router_*_115200, slzb06Mg26_openthread_rcp_*_460800 .gbl): downloaded into DIR, with
          DIR/release-source.json (tag, page, URL of each file). Nothing found is no error.
    tools/radio-images-update.py plan --incoming DIR --builder BUILDER-CHECKOUT [--force-build] [--built-marker]
          which modes must be built: those no downloaded image makes newer and whose builder manifest names another
          SDK than the shipped image was built with (or one not known). Prints JSON; outputs build_manifests (a JSON
          list for a matrix), need_build, builder_commit, sdk.
    tools/radio-images-update.py update --incoming DIR [--body PR-BODY.md] [--dry-run]
                                        [--builder-commit SHA] [--build-run URL] [--container IMAGE]
          every .gbl in DIR (recursively) checked; per mode the newest one, if it is newer than what firmware.json and
          efr32/third_party_images.json ship, pinned into efr32/third_party_images.json and firmware.json's
          radio_third_party. Outputs changed, branch, title (and the PR body into --body).

Nothing is signed here: firmware.json.sig then no longer matches, and tools/make-release.sh signs it again with the
release key (which never lives on GitHub) - merge the pull request, then make a release.

Versions: the EmberZNet version in the NCP's and the router's file name (8.0.3.0), the OpenThread version and the SDK
in the RCP's (slzb06Mg26_openthread_rcp_2.5.3.0_GitHub-<commit>_gsdk_2024.6.3_460800.gbl: 2.5.3.0, then 2024.6.3).
Only a newer one is taken; the same version again (another build, another commit) is skipped.

Where the file goes: a release asset is pinned by its download URL (nothing stored here), as tools/pin-radio-image.py
pins one. A built image has no public URL, so it is stored in esp32/dist/ and pinned by its raw GitHub URL there
(DIST_URL, the gateway's default update folder) - as is every image when the shipped ones already live in esp32/dist/.
apply_update() is the one place that knows this layout.
"""
import argparse
import hashlib
import importlib.util
import json
import os
import re
import shutil
import sys
import urllib.request
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parent
sys.path.insert(0, str(HERE))
sys.path.insert(0, str(ROOT / 'efr32' / 'tools'))
import esp32_fw_dist as dist  # noqa: E402
import gbl  # noqa: E402


def _load(name, path):
    spec = importlib.util.spec_from_file_location(name, str(path))
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


PIN = _load('pin_radio_image', HERE / 'pin-radio-image.py')

BUILDER = 'darkxst/silabs-firmware-builder'
BUILDER_BRANCH = 'SiSDK'
API = 'https://api.github.com'
DIST_URL = 'https://raw.githubusercontent.com/falco81/ZIGMon/main/esp32/dist/'
MIN_SIZE = 16 * 1024                         # an EmberZNet or OpenThread image is hundreds of KB
APP_AT = 0x08006000                          # the application area (the bootloader below it)
MODES = ('zigbee_ncp', 'zigbee_router', 'thread_rcp')
SHORT = {'zigbee_ncp': 'NCP', 'zigbee_router': 'router', 'thread_rcp': 'RCP'}
MANIFESTS = {'zigbee_ncp': 'manifests/smlight/slzb06Mg26_zigbee_ncp.yaml',
             'zigbee_router': 'manifests/smlight/slzb06Mg26_zigbee_router.yaml',
             'thread_rcp': 'manifests/smlight/slzb06Mg26_openthread_rcp.yaml'}
FW_TYPE = {'zigbee_ncp': 'zigbee_ncp', 'zigbee_router': 'zigbee_router', 'thread_rcp': 'openthread_rcp'}
BAUD = {'zigbee_ncp': 115200, 'zigbee_router': 115200, 'thread_rcp': 460800}
V = r'(\d{1,4}(?:\.\d{1,4}){2,3})'
NAME_RE = {
    'zigbee_ncp': re.compile(r'^slzb06Mg26_zigbee_ncp_' + V + r'_sw_flow_115200\.gbl$'),
    'zigbee_router': re.compile(r'^slzb06Mg26_zigbee_router_' + V + r'_115200\.gbl$'),
    'thread_rcp': re.compile(r'^slzb06Mg26_openthread_rcp_' + V + r'(?:_([A-Za-z]{1,16})-([0-9a-fA-F]{6,40}))?'
                             r'_gsdk_' + V + r'_460800\.gbl$'),
}


def vtuple(s):
    return tuple(int(x) for x in str(s).split('.'))


def parse_name(name):
    """{'mode','version','sdk','commit','key'} of a builder file name, or None. key orders versions of one mode."""
    for mode, rx in NAME_RE.items():
        m = rx.match(name)
        if not m:
            continue
        if mode == 'thread_rcp':
            ver, _src, commit, sdk = m.groups()
            return {'mode': mode, 'version': ver, 'sdk': sdk, 'commit': (commit or '').lower(),
                    'key': (vtuple(ver), vtuple(sdk))}
        return {'mode': mode, 'version': m.group(1), 'sdk': '', 'commit': '', 'key': (vtuple(m.group(1)),)}
    return None


def entry_key(e):
    """The version key of a shipped pin (its file name first, else its version), or None."""
    p = parse_name(str(e.get('file') or ''))
    if p and p['mode'] == e.get('mode'):
        return p['key']
    try:
        k = (vtuple(e.get('version')),)
    except ValueError:
        return None
    if e.get('mode') == 'thread_rcp':                 # an SDK not known: the same OpenThread version is never newer
        try:
            return k + (vtuple(e['sdk']) if e.get('sdk') else (9999,),)
        except ValueError:
            return k + ((9999,),)
    return k


def is_newer(new_key, old_key):
    return old_key is None or new_key > old_key


def gbl_metadata(data):
    """The builder's JSON metadata (the GBL METADATA tag commander writes), or {}."""
    try:
        tags = gbl.parse(bytes(data))
    except gbl.GblError:
        return {}
    for tid, _name, body in tags:
        if tid == gbl.TAG_METADATA:
            text = body.decode('utf-8', 'replace')
            a, b = text.find('{'), text.rfind('}')
            if a >= 0 and b > a:
                try:
                    m = json.loads(text[a:b + 1])
                    return m if isinstance(m, dict) else {}
                except ValueError:
                    return {}
    return {}


def verify(name, data):
    """The checks of a candidate image; its facts ({'mode','version','sdk','commit','key','size','sha256','app',
    'metadata'}) or ValueError with why it is refused."""
    data = bytes(data)
    p = parse_name(name)
    if not p:
        raise ValueError('%s: not a file name of an SLZB-06Mg26 NCP, router or RCP image' % name)
    if not MIN_SIZE <= len(data) <= dist.RADIO_MAX:
        raise ValueError('%s: %d bytes (an image is %d bytes to 1 MB)' % (name, len(data), MIN_SIZE))
    try:
        s = gbl.summary(data)                                  # efr32/tools/gbl.py: tags, END CRC, residue
    except gbl.GblError as x:
        raise ValueError('%s: not a valid GBL: %s' % (name, x))
    if s['encrypted']:
        raise ValueError('%s: an encrypted GBL' % name)
    if s['bootloader_upgrade'] or s['se_upgrade']:
        raise ValueError('%s: it carries a bootloader or Secure Engine upgrade' % name)
    if s['start'] is None or s['start'] < APP_AT or not s['prog_bytes']:
        raise ValueError('%s: it does not write the application area only (from 0x%08X)' % (name, APP_AT))
    sha = hashlib.sha256(data).hexdigest()
    try:                                                       # exactly the gateway's checks (efr_boot.cpp gblCheck)
        app = dist.third_party_check({'mode': p['mode'], 'size': len(data), 'sha256': sha}, data)
    except ValueError as x:
        raise ValueError('%s: %s' % (name, x))
    meta = gbl_metadata(data)
    if meta:
        if meta.get('fw_type') and meta['fw_type'] != FW_TYPE[p['mode']]:
            raise ValueError('%s: its metadata says fw_type %s' % (name, meta['fw_type']))
        if meta.get('baudrate') and int(meta['baudrate']) != BAUD[p['mode']]:
            raise ValueError('%s: its metadata says %s baud' % (name, meta['baudrate']))
        mv = str(meta.get('ezsp_version') or meta.get('ot_rcp_version') or '')
        if mv and p['version'] not in mv:
            raise ValueError('%s: its metadata says version %s' % (name, mv))
        if p['sdk'] and meta.get('sdk_version') and str(meta['sdk_version']) != p['sdk']:
            raise ValueError('%s: its metadata says SDK %s' % (name, meta['sdk_version']))
    sdk = p['sdk'] or str(meta.get('sdk_version') or '')
    return dict(p, sdk=sdk, size=len(data), sha256=sha, app=app, metadata=meta)


# ---- what is shipped now

def shipped(root=ROOT):
    """{mode: (key, entry)}: the newest of firmware.json's radio_third_party and efr32/third_party_images.json's pins."""
    out = {}
    lists = []
    for path, key in ((root / 'efr32' / 'third_party_images.json', 'images'),     # the pins first (they carry 'sdk')
                      (root / 'esp32' / 'dist' / 'firmware.json', 'radio_third_party')):
        try:
            lists.append(json.loads(path.read_text()).get(key) or [])
        except (OSError, ValueError):
            pass
    for lst in lists:
        for e in lst:
            if not isinstance(e, dict) or e.get('mode') not in MODES:
                continue
            k = entry_key(e)
            if k is not None and (e['mode'] not in out or k > out[e['mode']][0]):
                out[e['mode']] = (k, e)
    return out


def shipped_sdk(mode, root=ROOT):
    """The SDK the shipped image of a mode was built with ('' when not known)."""
    cur = shipped(root).get(mode)
    if not cur:
        return ''
    e = cur[1]
    p = parse_name(str(e.get('file') or ''))
    return str(e.get('sdk') or (p['sdk'] if p else '') or '')


# ---- GitHub releases of the builder

def http_get(url, token=None, accept=None):
    req = urllib.request.Request(url, headers={'User-Agent': 'zigmon-radio-images'})
    if accept:
        req.add_header('Accept', accept)
    if token and url.startswith(API + '/'):
        req.add_header('Authorization', 'Bearer ' + token)
    with urllib.request.urlopen(req, timeout=60) as r:
        return r.read()


def release_assets(releases):
    """{mode: (release, asset)}: per mode the newest non-draft, non-prerelease release that carries its image."""
    out = {}
    for rel in releases:
        if not isinstance(rel, dict) or rel.get('draft') or rel.get('prerelease'):
            continue
        for a in rel.get('assets') or []:
            p = parse_name(str(a.get('name') or ''))
            if not p or not str(a.get('browser_download_url') or '').startswith('https://'):
                continue
            if p['mode'] not in out or p['key'] > parse_name(out[p['mode']][1]['name'])['key']:
                out[p['mode']] = (rel, a)
    return out


def fetch_release(out_dir, repo=BUILDER, token=None, get=http_get):
    out_dir = Path(out_dir)
    out_dir.mkdir(parents=True, exist_ok=True)
    try:
        rels = json.loads(get('%s/repos/%s/releases?per_page=30' % (API, repo), token, 'application/vnd.github+json'))
    except (OSError, ValueError) as x:                 # urllib's errors are OSErrors: then the images are built
        print('::warning::the releases of %s did not read: %s' % (repo, x))
        rels = []
    found = release_assets(rels if isinstance(rels, list) else [])
    src = {}
    for mode in MODES:
        if mode not in found:
            continue
        rel, a = found[mode]
        data = get(a['browser_download_url'], token)
        if a.get('size') not in (None, len(data)):
            raise ValueError('%s: %d bytes downloaded, the release says %s' % (a['name'], len(data), a['size']))
        dg = str(a.get('digest') or '')
        if dg.startswith('sha256:') and dg[7:] != hashlib.sha256(data).hexdigest():
            raise ValueError('%s: not the SHA-256 the release says' % a['name'])
        (out_dir / a['name']).write_bytes(data)
        src[a['name']] = {'kind': 'release', 'tag': rel.get('tag_name') or '', 'page': rel.get('html_url') or '',
                          'url': a['browser_download_url']}
    (out_dir / 'release-source.json').write_text(json.dumps(src, indent=1, sort_keys=True) + '\n')
    return src


# ---- the plan: what must be built

def manifest_sdk(builder, mode):
    """The SDK version a builder manifest names ('2024.6.3' of sdk: "simplicity_sdk:2024.6.3"), or ''."""
    try:
        text = (Path(builder) / MANIFESTS[mode]).read_text()
    except OSError:
        return ''
    m = re.search(r'^sdk:\s*["\']?[a-z_]+:([0-9.]+)["\']?\s*$', text, re.M)
    return m.group(1) if m else ''


def incoming(dir_):
    """[(path, name)] of the .gbl files under dir_, sorted."""
    d = Path(dir_)
    return sorted(((p, p.name) for p in d.rglob('*.gbl') if p.is_file()), key=lambda x: (x[1], str(x[0])))


def plan(incoming_dir, builder, root=ROOT, force=False, built_marker=False):
    cur = shipped(root)
    build, why = [], {}
    for mode in MODES:
        best = None
        for path, name in incoming(incoming_dir):
            p = parse_name(name)
            if p and p['mode'] == mode and (best is None or p['key'] > best['key']):
                best = p
        old = cur.get(mode, (None, None))[0]
        if best and is_newer(best['key'], old):
            why[mode] = 'a release has %s' % best['version']
            continue
        if not (Path(builder) / MANIFESTS[mode]).is_file():
            why[mode] = 'the builder has no %s' % MANIFESTS[mode]
            continue
        want, have = manifest_sdk(builder, mode), shipped_sdk(mode, root)
        if force:
            why[mode] = 'build forced'
        elif not want:
            why[mode] = 'the manifest names no SDK'
            continue
        elif have and vtuple(want) <= vtuple(have):
            why[mode] = 'SDK %s, as shipped' % want
            continue
        elif not have and built_marker:
            why[mode] = 'SDK %s already built from this builder commit' % want
            continue
        else:
            why[mode] = 'SDK %s (shipped: %s)' % (want, have or 'not known')
        build.append(MANIFESTS[mode])
    return {'build_manifests': build, 'need_build': bool(build), 'why': why,
            'sdk': sorted({manifest_sdk(builder, m) for m in MODES} - {''})}


# ---- the update

def ships_in_dist(root=ROOT):
    """True when the shipped third-party images already live in esp32/dist (the layout of the repository)."""
    d = root / 'esp32' / 'dist'
    return any((d / str(e.get('file') or '-')).is_file() for _k, e in shipped(root).values())


def choose(candidates, root=ROOT):
    """{mode: candidate} of the candidates that are newer than what is shipped (the newest per mode; a release
    before a build of the same version)."""
    cur = shipped(root)
    best = {}
    for c in candidates:
        m = c['mode']
        if m not in best or c['key'] > best[m]['key'] or (c['key'] == best[m]['key'] and c['source']['kind'] == 'release'
                                                           and best[m]['source']['kind'] != 'release'):
            best[m] = c
    return {m: c for m, c in best.items() if is_newer(c['key'], cur.get(m, (None, None))[0])}


def apply_update(chosen, root=ROOT):
    """Writes the chosen images: their pins into efr32/third_party_images.json (replacing the pin of the mode, in place),
    the .gbl into esp32/dist when it is stored here (the one it replaces removed), firmware.json's radio_third_party
    copied from the pins as tools/esp32_fw_dist.py does. firmware.json.sig is left alone (stale until the release)."""
    pins_path = root / 'efr32' / 'third_party_images.json'
    m = json.loads(pins_path.read_text())
    images = list(m.get('images') or [])
    store_all = ships_in_dist(root)
    ddir = root / 'esp32' / 'dist'
    for mode in MODES:
        c = chosen.get(mode)
        if not c:
            continue
        store = store_all or c['source']['kind'] != 'release'
        e = {'mode': mode, 'target': dist.RADIO_TARGET, 'board': dist.RADIO_BOARD, 'product': PIN.PRODUCTS[mode],
             'version': c['version'], 'file': c['name'], 'url': DIST_URL + c['name'] if store else c['source']['url'],
             'size': c['size'], 'sha256': c['sha256'], 'source': BUILDER, 'license': PIN.LICENSE}
        why = dist.third_party_problem(e)
        if why:
            raise ValueError('%s: %s' % (c['name'], why))
        if c['sdk']:
            e['sdk'] = c['sdk']
        e['origin'] = c['source']['what']
        old = next((x for x in images if x.get('mode') == mode), None)
        if old and old.get('file') != c['name'] and (ddir / str(old.get('file'))).is_file():
            (ddir / str(old['file'])).unlink()
        if store:
            shutil.copyfile(str(c['path']), str(ddir / c['name']))
        c['stored'] = store
        c['url'] = e['url']
        if old is not None:
            images[images.index(old)] = e
        else:
            images.append(e)
    m['images'] = images
    pins_path.write_text(json.dumps(m, indent=2, ensure_ascii=False) + '\n')
    fw = ddir / 'firmware.json'
    if fw.is_file():
        man = json.loads(fw.read_text())
        tp = dist.third_party_images(root / 'efr32')
        if 'radio_third_party' in man:
            man['radio_third_party'] = tp
        else:                                           # after radio_builds, as write_manifest puts it
            out = {}
            for k, v in man.items():
                if k == 'source':
                    out['radio_third_party'] = tp
                out[k] = v
            out.setdefault('radio_third_party', tp)
            man = out
        if not tp:
            man.pop('radio_third_party', None)
        fw.write_text(json.dumps(man, indent=1, sort_keys=False) + '\n')


def branch_and_title(chosen):
    parts = [(SHORT[m], chosen[m]) for m in MODES if m in chosen]
    title = 'EFR32MG26 radio images: ' + ', '.join(
        '%s %s' % (s, c['version'] + (' (SDK %s)' % c['sdk'] if c['mode'] == 'thread_rcp' and c['sdk'] else ''))
        for s, c in parts)
    branch = 'radio-images/' + '-'.join('%s-%s' % (s.lower(), c['version'] + ('-' + c['sdk'] if c['mode'] == 'thread_rcp'
                                                                              and c['sdk'] else '')) for s, c in parts)
    return re.sub(r'[^A-Za-z0-9._/-]', '-', branch), title


def pr_body(chosen, before, skipped):
    lines = ['New community builds of the EFR32MG26 images for the SMLIGHT SLZB-06Mg26 (the gateway\'s radio modes, '
             'esp32/PROTOCOL.md 14.8), found by the weekly workflow `.github/workflows/radio-images.yml`.', '',
             '| Mode | Was | Now | File | Size | SHA-256 | Source |', '|---|---|---|---|---|---|---|']
    for mode in MODES:
        c = chosen.get(mode)
        if not c:
            continue
        old = before.get(mode)
        was = (old[1].get('file') or old[1].get('version')) if old else 'none'
        lines.append('| %s | `%s` | %s%s | `%s` | %d bytes | `%s` | %s |' % (
            mode, was, c['version'], ' (SDK %s)' % c['sdk'] if c['sdk'] else '', c['name'], c['size'], c['sha256'],
            c['source']['what'] + ('; stored in `esp32/dist/`' if c.get('stored') else '; pinned by its release URL')))
    if skipped:
        lines += ['', 'Not taken:'] + ['- %s' % s for s in skipped]
    lines += ['', 'Each image was checked as the gateway checks it (`efr32/tools/gbl.py` and `tools/esp32_fw_dist.py`): '
              'the GBL parses and its END CRC is right, it writes from 0x08006000 only, no bootloader or Secure Engine '
              'upgrade, its application type is its mode\'s, its size is sane, and the builder\'s metadata agrees with '
              'the file name.', '',
              '**Nothing is signed here** (the release key never lives on GitHub): `esp32/dist/firmware.json` now lists '
              'the new `radio_third_party` and `firmware.json.sig` no longer matches it, so gateways and ZIGMon refuse '
              'the manifest from `main` until it is signed. **Merge, then make a release to sign** '
              '(`tools/make-release.sh` signs `firmware.json` again).', '',
              '**Hardware warning.** These are community builds (not SMLIGHT\'s, not tested on this board by ZIGMon). '
              'A coordinator (NCP) update with a new major EmberZNet / EZSP version may need a newer Zigbee2MQTT (the '
              '`ember` adapter); check its release notes before switching a gateway that runs the network. Switching '
              'the mode or the image stays a REPLACE-confirmed action on each gateway.']
    return '\n'.join(lines) + '\n'


def update(incoming_dir, root=ROOT, dry_run=False, provenance=None):
    """(chosen, skipped, before): checks every incoming .gbl, applies the newer ones unless dry_run."""
    provenance = provenance or {}
    try:
        rsrc = json.loads((Path(incoming_dir) / 'release-source.json').read_text())
    except (OSError, ValueError):
        rsrc = {}
    for f in Path(incoming_dir).rglob('release-source.json'):
        try:
            rsrc.update(json.loads(f.read_text()))
        except (OSError, ValueError):
            pass
    cands, skipped = [], []
    for path, name in incoming(incoming_dir):
        try:
            c = verify(name, path.read_bytes())
        except ValueError as x:
            skipped.append('refused: %s' % x)
            continue
        r = rsrc.get(name)
        if r and r.get('kind') == 'release' and str(r.get('url') or '').startswith('https://'):
            c['source'] = {'kind': 'release', 'url': r['url'],
                           'what': 'release %s of %s (%s)' % (r.get('tag'), BUILDER, r.get('page') or r['url'])}
        else:
            what = 'built from %s@%s' % (BUILDER, provenance.get('builder_commit') or BUILDER_BRANCH)
            if provenance.get('container'):
                what += ' in %s' % provenance['container']
            if provenance.get('build_run'):
                what += ' (run %s)' % provenance['build_run']
            c['source'] = {'kind': 'build', 'what': what}
        c['name'], c['path'] = name, path
        cands.append(c)
    before = shipped(root)
    chosen = choose(cands, root)
    for c in cands:
        if c['mode'] not in chosen or chosen[c['mode']] is not c:
            old = before.get(c['mode'])
            skipped.append('%s: %s' % (c['name'], 'not newer than the shipped %s' % (old[1].get('file') or old[1].get(
                'version')) if old and not is_newer(c['key'], old[0]) else 'another image of its mode is taken'))
    if chosen and not dry_run:
        apply_update(chosen, root)
    return chosen, skipped, before


def gh_output(**kw):
    path = os.environ.get('GITHUB_OUTPUT')
    if not path:
        return
    with open(path, 'a') as f:
        for k, v in kw.items():
            v = v if isinstance(v, str) else json.dumps(v)
            f.write('%s=%s\n' % (k, v.replace('\n', ' ')))


def main(argv):
    ap = argparse.ArgumentParser(description=__doc__.split('\n\n')[0])
    ap.add_argument('--root', default=str(ROOT), help=argparse.SUPPRESS)
    sub = ap.add_subparsers(dest='cmd', required=True)
    f = sub.add_parser('fetch-release')
    f.add_argument('--out', required=True)
    f.add_argument('--repo', default=BUILDER)
    p = sub.add_parser('plan')
    p.add_argument('--incoming', required=True)
    p.add_argument('--builder', required=True)
    p.add_argument('--force-build', action='store_true')
    p.add_argument('--built-marker', action='store_true', help='this builder commit was built already (a cache hit)')
    u = sub.add_parser('update')
    u.add_argument('--incoming', required=True)
    u.add_argument('--body')
    u.add_argument('--dry-run', action='store_true')
    u.add_argument('--builder-commit', default='')
    u.add_argument('--build-run', default='')
    u.add_argument('--container', default='')
    a = ap.parse_args(argv)
    root = Path(a.root).resolve()
    if a.cmd == 'fetch-release':
        src = fetch_release(a.out, a.repo, os.environ.get('GITHUB_TOKEN') or None)
        for name, s in sorted(src.items()):
            print('release %s: %s' % (s['tag'], name))
        if not src:
            print('no release of %s carries an SLZB-06Mg26 image' % a.repo)
        gh_output(release_files=str(len(src)))
        return 0
    if a.cmd == 'plan':
        r = plan(a.incoming, a.builder, root, a.force_build, a.built_marker)
        print(json.dumps(r, indent=1))
        gh_output(build_manifests=r['build_manifests'], need_build='true' if r['need_build'] else 'false',
                  sdk=','.join(r['sdk']))
        return 0
    chosen, skipped, before = update(a.incoming, root, a.dry_run, {'builder_commit': a.builder_commit,
                                                                   'build_run': a.build_run, 'container': a.container})
    for s in skipped:
        print(s)
    if not chosen:
        print('nothing newer than what is shipped')
        gh_output(changed='false')
        return 0
    branch, title = branch_and_title(chosen)
    for m in MODES:
        if m in chosen:
            c = chosen[m]
            print('%s: %s (%d bytes, sha256 %s)%s' % (m, c['name'], c['size'], c['sha256'], ' [dry run]' if a.dry_run else ''))
    if a.body:
        Path(a.body).write_text(pr_body(chosen, before, skipped))
    print('branch %s\ntitle %s' % (branch, title))
    gh_output(changed='true', branch=branch, title=title)
    return 0


if __name__ == '__main__':
    try:
        sys.exit(main(sys.argv[1:]))
    except ValueError as x:
        print('refused: %s' % x)
        sys.exit(1)
