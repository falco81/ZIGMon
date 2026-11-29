#!/usr/bin/env python3
"""(radio modes, esp32/PROTOCOL.md 14.8) The weekly check for newer EFR32MG26 radio images of the SMLIGHT SLZB-06Mg26:
the community builds of darkxst/silabs-firmware-builder (branch SiSDK, manifests/smlight/slzb06Mg26_*.yaml) for the
gateway's third-party modes, and ZIGMon's own variants of them (efr32/manifests/*.yaml, built with the same builder).
Used by .github/workflows/radio-images.yml and runnable by hand:

    tools/radio-images-update.py fetch-release --out DIR
          the newest release of the builder that carries an image of each mode (slzb06Mg26_zigbee_ncp_*_sw_flow_115200,
          slzb06Mg26_zigbee_router_*_115200, slzb06Mg26_openthread_rcp_*_460800 .gbl): downloaded into DIR, with
          DIR/release-source.json (tag, page, URL of each file). Nothing found is no error.
    tools/radio-images-update.py plan --incoming DIR --builder BUILDER-CHECKOUT [--force-build] [--built-marker]
          what must be built: a standard mode no downloaded image makes newer and whose builder manifest names another
          SDK than the shipped image was built with (or one not known, unless --built-marker); a variant whose manifest
          or SDK is not the one its shipped build was made from, or that has none. Prints JSON; outputs build_manifests
          (a JSON list for a matrix, paths in the builder after efr32/manifests is copied into manifests/smlight),
          need_build, standard_build, sdk.
    tools/radio-images-update.py update --incoming DIR [--body PR-BODY.md] [--dry-run]
                                        [--builder-commit SHA] [--build-run URL] [--container IMAGE]
          every .gbl in DIR (recursively) checked; per kind (a mode, or a mode and a variant) the one to take, stored
          in esp32/dist/ and pinned in efr32/third_party_images.json ('images' for the standard modes, 'variants' for
          ours). Outputs changed, branch, title (and the PR body into --body).

esp32/dist/firmware.json and its signature are never touched: tools/build-firmware.sh writes firmware.json (its
radio_third_party copied from the pins) and tools/make-release.sh signs it with the release key, which never lives on
GitHub - merge the pull request, then make a release.

Versions: the EmberZNet version in the NCP's and the router's file name (8.0.3.0), the OpenThread version and the SDK
in the RCP's (slzb06Mg26_openthread_rcp_2.5.3.0_GitHub-<commit>_gsdk_2024.6.3_460800.gbl: 2.5.3.0, then 2024.6.3).
A standard image is taken only when newer; the same version again (another build, another commit) is skipped. A
variant (slzb06Mg26_zigbee_router_64children_8.0.3.0_115200.gbl from efr32/manifests/slzb06Mg26_zigbee_router_
64children.yaml) is also taken when its manifest or SDK changed (its pin records manifest_sha256 and sdk).

Variants go into firmware.json's radio_third_party too, at the next tools/build-firmware.sh (tools/esp32_fw_dist.py:
a pin of their own with "variant" and "variant_label"; the gateway takes one pin per mode and variant), and are
offered on the EFR32 radio page next to the standard build. apply_update() is the one place that knows this layout.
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
DIST_URL = dist.DIST_URL                     # the gateway's default update folder (core_ghlogic.h DEFAULT_URL)
MIN_SIZE = 16 * 1024                         # an EmberZNet or OpenThread image is hundreds of KB
APP_AT = 0x08006000                          # the application area (the bootloader below it)
MODES = ('zigbee_ncp', 'zigbee_router', 'thread_rcp')
SHORT = {'zigbee_ncp': 'NCP', 'zigbee_router': 'router', 'thread_rcp': 'RCP'}
BASE = {'zigbee_ncp': 'zigbee_ncp', 'zigbee_router': 'zigbee_router', 'thread_rcp': 'openthread_rcp'}
MODE_OF = {v: k for k, v in BASE.items()}
MANIFEST_DIR = 'manifests/smlight'
MANIFESTS = {m: '%s/slzb06Mg26_%s.yaml' % (MANIFEST_DIR, BASE[m]) for m in MODES}
FW_TYPE = {'zigbee_ncp': 'zigbee_ncp', 'zigbee_router': 'zigbee_router', 'thread_rcp': 'openthread_rcp'}
BAUD = {'zigbee_ncp': 115200, 'zigbee_router': 115200, 'thread_rcp': 460800}
V = r'(\d{1,4}(?:\.\d{1,4}){2,3})'
VAR = r'(?:([a-z0-9]{0,19}[a-z][a-z0-9]{0,19})_)?'          # a variant has a letter; a version has none
NAME_RE = {
    'zigbee_ncp': re.compile(r'^slzb06Mg26_zigbee_ncp_' + VAR + V + r'_sw_flow_115200\.gbl$'),
    'zigbee_router': re.compile(r'^slzb06Mg26_zigbee_router_' + VAR + V + r'_115200\.gbl$'),
    'thread_rcp': re.compile(r'^slzb06Mg26_openthread_rcp_' + VAR + V + r'(?:_([A-Za-z]{1,16})-([0-9a-fA-F]{6,40}))?'
                             r'_gsdk_' + V + r'_460800\.gbl$'),
}
VARIANT_MANIFEST_RE = re.compile(r'^slzb06Mg26_(zigbee_ncp|zigbee_router|openthread_rcp)_([a-z0-9]{0,19}[a-z][a-z0-9]{0,19})'
                                 r'\.yaml$')


def vtuple(s):
    return tuple(int(x) for x in str(s).split('.'))


def kind(mode, variant=''):
    return mode + ('/' + variant if variant else '')


def parse_name(name):
    """{'mode','variant','kind','version','sdk','commit','key'} of a builder file name, or None."""
    for mode, rx in NAME_RE.items():
        m = rx.match(name)
        if not m:
            continue
        if mode == 'thread_rcp':
            variant, ver, _src, commit, sdk = m.groups()
            key = (vtuple(ver), vtuple(sdk))
        else:
            variant, ver = m.groups()
            sdk, commit, key = '', '', (vtuple(ver),)
        variant = variant or ''
        return {'mode': mode, 'variant': variant, 'kind': kind(mode, variant), 'version': ver, 'sdk': sdk,
                'commit': (commit or '').lower(), 'key': key}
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
    """The checks of a candidate image; its facts (parse_name's and 'size','sha256','app','metadata') or ValueError."""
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


# ---- our variants (efr32/manifests)

def variant_manifests(root=ROOT):
    """{kind: path} of efr32/manifests/slzb06Mg26_<base>_<variant>.yaml."""
    out = {}
    d = Path(root) / 'efr32' / 'manifests'
    for p in sorted(d.glob('*.yaml')) if d.is_dir() else []:
        m = VARIANT_MANIFEST_RE.match(p.name)
        if m:
            out[kind(MODE_OF[m.group(1)], m.group(2))] = p
    return out


def file_sha256(path):
    return hashlib.sha256(Path(path).read_bytes()).hexdigest()


# ---- what is shipped now

def _pins(root):
    try:
        return json.loads((Path(root) / 'efr32' / 'third_party_images.json').read_text())
    except (OSError, ValueError):
        return {}


def shipped(root=ROOT):
    """{kind: (key, entry)}: the standard modes from efr32/third_party_images.json's images and firmware.json's
    radio_third_party (the newest of them), the variants from the pins' variants."""
    out = {}
    lists = [(_pins(root).get('images') or [], False)]
    try:
        lists.append((json.loads((Path(root) / 'esp32' / 'dist' / 'firmware.json').read_text()).get('radio_third_party') or [], False))
    except (OSError, ValueError):
        pass
    lists.append((_pins(root).get('variants') or [], True))
    for lst, variants in lists:
        for e in lst:
            if not isinstance(e, dict) or e.get('mode') not in MODES or bool(e.get('variant')) != variants:
                continue
            k = entry_key(e)
            kd = kind(e['mode'], e.get('variant') or '')
            if k is not None and (kd not in out or k > out[kd][0]):
                out[kd] = (k, e)
    return out


def shipped_sdk(kd, root=ROOT):
    """The SDK the shipped image of a kind was built with ('' when not known)."""
    cur = shipped(root).get(kd)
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
    """{mode: (release, asset)}: per standard mode the newest non-draft, non-prerelease release that carries its image
    (a variant's name is never taken from a release: ours are built here)."""
    out = {}
    for rel in releases:
        if not isinstance(rel, dict) or rel.get('draft') or rel.get('prerelease'):
            continue
        for a in rel.get('assets') or []:
            p = parse_name(str(a.get('name') or ''))
            if not p or p['variant'] or not str(a.get('browser_download_url') or '').startswith('https://'):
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

def manifest_sdk(path):
    """The SDK version a manifest names ('2024.6.3' of sdk: "simplicity_sdk:2024.6.3"), or ''."""
    try:
        text = Path(path).read_text()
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
    build, why, standard = [], {}, False
    for mode in MODES:
        best = None
        for _path, name in incoming(incoming_dir):
            p = parse_name(name)
            if p and p['kind'] == mode and (best is None or p['key'] > best['key']):
                best = p
        old = cur.get(mode, (None, None))[0]
        if best and is_newer(best['key'], old):
            why[mode] = 'a release has %s' % best['version']
            continue
        if not (Path(builder) / MANIFESTS[mode]).is_file():
            why[mode] = 'the builder has no %s' % MANIFESTS[mode]
            continue
        want, have = manifest_sdk(Path(builder) / MANIFESTS[mode]), shipped_sdk(mode, root)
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
        standard = True
    sdks = {manifest_sdk(Path(builder) / MANIFESTS[m]) for m in MODES}
    for kd, path in variant_manifests(root).items():      # ours: no release, built when anything of it changed
        pin = cur.get(kd, (None, {}))[1]
        want = manifest_sdk(path)
        sdks.add(want)
        base = Path(builder) / MANIFESTS[kd.split('/')[0]]
        if not base.parent.is_dir():
            why[kd] = 'the builder has no %s' % MANIFEST_DIR
            continue
        if force:
            why[kd] = 'build forced'
        elif not pin:
            why[kd] = 'no build of it is shipped'
        elif pin.get('manifest_sha256') != file_sha256(path):
            why[kd] = 'its manifest changed'
        elif want and pin.get('sdk') != want:
            why[kd] = 'SDK %s (shipped: %s)' % (want, pin.get('sdk') or 'not known')
        else:
            why[kd] = 'built from this manifest and SDK already'
            continue
        build.append('%s/%s' % (MANIFEST_DIR, path.name))
    return {'build_manifests': build, 'need_build': bool(build), 'standard_build': standard, 'why': why,
            'sdk': sorted(sdks - {''})}


# ---- the update

def choose(candidates, root=ROOT):
    """{kind: candidate} to take: per kind the newest (a release before a build of the same version); a standard one
    only when newer than shipped, a variant also when its manifest or SDK is not its shipped build's."""
    cur = shipped(root)
    best = {}
    for c in candidates:
        k = c['kind']
        if k not in best or c['key'] > best[k]['key'] or (c['key'] == best[k]['key'] and c['source']['kind'] == 'release'
                                                           and best[k]['source']['kind'] != 'release'):
            best[k] = c
    out = {}
    for k, c in best.items():
        old_key, old = cur.get(k, (None, None))
        if is_newer(c['key'], old_key):
            out[k] = c
        elif c['variant'] and old_key == c['key'] and (old.get('manifest_sha256') != c.get('manifest_sha256')
                                                       or (c['sdk'] and old.get('sdk') != c['sdk'])):
            out[k] = c
    return out


def order(kinds):
    """The kinds in a fixed order: the standard modes, then the variants by name."""
    return sorted(kinds, key=lambda k: (MODES.index(k.split('/')[0]), '/' in k, k))


def apply_update(chosen, root=ROOT):
    """Writes the chosen images: each .gbl into esp32/dist (the file it replaces removed) and its pin, by its raw URL
    there, into efr32/third_party_images.json - a standard mode's in 'images' (replacing the mode's pin in place), a
    variant's in 'variants'. esp32/dist/firmware.json and firmware.json.sig are not touched."""
    pins_path = Path(root) / 'efr32' / 'third_party_images.json'
    m = json.loads(pins_path.read_text())
    ddir = Path(root) / 'esp32' / 'dist'
    for k in order(chosen):
        c = chosen[k]
        key = 'variants' if c['variant'] else 'images'
        lst = list(m.get(key) or [])
        product = PIN.PRODUCTS[c['mode']] + (' (%s)' % c['variant'] if c['variant'] else '')
        e = {'mode': c['mode']}
        if c['variant']:
            e['variant'] = c['variant']
        e.update({'target': dist.RADIO_TARGET, 'board': dist.RADIO_BOARD, 'product': product, 'version': c['version'],
                  'file': c['name'], 'url': DIST_URL + c['name'], 'size': c['size'], 'sha256': c['sha256'],
                  'source': BUILDER, 'license': PIN.LICENSES.get(c['mode'], PIN.LICENSE)})
        why = dist.third_party_problem(e)
        if why:
            raise ValueError('%s: %s' % (c['name'], why))
        if c['sdk']:
            e['sdk'] = c['sdk']
        if c['variant']:
            e['manifest'] = 'efr32/manifests/%s' % c['manifest']
            e['manifest_sha256'] = c['manifest_sha256']
        e['origin'] = c['source']['what']
        old = next((x for x in lst if x.get('mode') == c['mode'] and (x.get('variant') or '') == c['variant']), None)
        if old and old.get('file') != c['name'] and (ddir / str(old.get('file'))).is_file():
            (ddir / str(old['file'])).unlink()
        shutil.copyfile(str(c['path']), str(ddir / c['name']))
        if old is not None:
            lst[lst.index(old)] = e
        else:
            lst.append(e)
        m[key] = lst
    pins_path.write_text(json.dumps(m, indent=2, ensure_ascii=False) + '\n')


def label(c):
    s = SHORT[c['mode']] + (' ' + c['variant'] if c['variant'] else '')
    return s, c['version'] + (' (SDK %s)' % c['sdk'] if c['mode'] == 'thread_rcp' and c['sdk'] else '')


def branch_and_title(chosen):
    parts = [chosen[k] for k in order(chosen)]
    title = 'EFR32MG26 radio images: ' + ', '.join('%s %s' % label(c) for c in parts)
    branch = 'radio-images/' + '-'.join(
        '%s-%s' % ((SHORT[c['mode']] + ('-' + c['variant'] if c['variant'] else '')).lower(),
                   c['version'] + ('-' + c['sdk'] if c['mode'] == 'thread_rcp' and c['sdk'] else '')) for c in parts)
    if any(c['variant'] for c in parts):                 # a changed manifest of the same version: a branch of its own
        branch += '-' + hashlib.sha256(''.join(c.get('manifest_sha256') or c['sha256'] for c in parts).encode()).hexdigest()[:8]
    return re.sub(r'[^A-Za-z0-9._/-]', '-', branch), title


def pr_body(chosen, before, skipped):
    lines = ['New builds of the EFR32MG26 images for the SMLIGHT SLZB-06Mg26 (the gateway\'s radio modes, '
             'esp32/PROTOCOL.md 14.8), found by `.github/workflows/radio-images.yml`. Each `.gbl` is added to '
             '`esp32/dist/` and pinned in `efr32/third_party_images.json`.', '',
             '| Kind | Was | Now | File | Size | SHA-256 | Source |', '|---|---|---|---|---|---|---|']
    for k in order(chosen):
        c = chosen[k]
        old = before.get(k)
        was = (old[1].get('file') or old[1].get('version')) if old else 'none'
        lines.append('| %s | `%s` | %s%s | `%s` | %d bytes | `%s` | %s |' % (
            k, was, c['version'], ' (SDK %s)' % c['sdk'] if c['sdk'] else '', c['name'], c['size'], c['sha256'],
            c['source']['what'] + ('; manifest `efr32/manifests/%s`' % c['manifest'] if c['variant'] else '')))
    if skipped:
        lines += ['', 'Not taken:'] + ['- %s' % s for s in skipped]
    if any(c['variant'] for c in chosen.values()):
        lines += ['', 'Variants (ZIGMon\'s own manifests in `efr32/manifests/`) are pinned under `variants`; '
                  '`tools/build-firmware.sh` lists them in firmware.json\'s `radio_third_party` with their `variant` (one '
                  'pin per mode and variant), offered on the EFR32 radio page next to the standard build.']
    lines += ['', 'Each image was checked as the gateway checks it (`efr32/tools/gbl.py` and `tools/esp32_fw_dist.py`): '
              'the GBL parses and its END CRC is right, it writes from 0x08006000 only, no bootloader or Secure Engine '
              'upgrade, its application type is its mode\'s, its size is sane, and the builder\'s metadata agrees with '
              'the file name.', '',
              '**Nothing is signed here** (the release key never lives on GitHub), and `esp32/dist/firmware.json` and '
              '`firmware.json.sig` are not touched: `tools/build-firmware.sh` copies the pins into firmware.json\'s '
              '`radio_third_party` and `tools/make-release.sh` signs it. **Merge, then make a release to sign.**', '',
              '**Hardware warning.** These are community builds (not SMLIGHT\'s, not tested on this board by ZIGMon). '
              'A coordinator (NCP) update with a new major EmberZNet / EZSP version may need a newer Zigbee2MQTT (the '
              '`ember` adapter); check its release notes before switching a gateway that runs the network. Switching '
              'the mode or the image stays a REPLACE-confirmed action on each gateway.']
    return '\n'.join(lines) + '\n'


def update(incoming_dir, root=ROOT, dry_run=False, provenance=None):
    """(chosen, skipped, before): checks every incoming .gbl, applies the ones to take unless dry_run."""
    provenance = provenance or {}
    rsrc = {}
    for f in sorted(Path(incoming_dir).rglob('release-source.json')):
        try:
            rsrc.update(json.loads(f.read_text()))
        except (OSError, ValueError):
            pass
    variants = variant_manifests(root)
    cands, skipped = [], []
    for path, name in incoming(incoming_dir):
        try:
            c = verify(name, path.read_bytes())
            if c['variant']:
                if c['kind'] not in variants:
                    raise ValueError('%s: no manifest efr32/manifests/slzb06Mg26_%s_%s.yaml for its variant'
                                     % (name, BASE[c['mode']], c['variant']))
                c['manifest'] = variants[c['kind']].name
                c['manifest_sha256'] = file_sha256(variants[c['kind']])
        except ValueError as x:
            skipped.append('refused: %s' % x)
            continue
        r = rsrc.get(name)
        if r and r.get('kind') == 'release' and not c['variant'] and str(r.get('url') or '').startswith('https://'):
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
        if chosen.get(c['kind']) is not c:
            old = before.get(c['kind'])
            if old and chosen.get(c['kind']) is None:
                skipped.append('%s: not newer than the shipped %s' % (c['name'], old[1].get('file') or old[1].get('version')))
            else:
                skipped.append('%s: another image of its kind is taken' % c['name'])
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
                  standard_build='true' if r['standard_build'] else 'false', sdk=','.join(r['sdk']))
        return 0
    chosen, skipped, before = update(a.incoming, root, a.dry_run, {'builder_commit': a.builder_commit,
                                                                   'build_run': a.build_run, 'container': a.container})
    for s in skipped:
        print(s)
    if not chosen:
        print('nothing to take')
        gh_output(changed='false')
        return 0
    branch, title = branch_and_title(chosen)
    for k in order(chosen):
        c = chosen[k]
        print('%s: %s (%d bytes, sha256 %s)%s' % (k, c['name'], c['size'], c['sha256'], ' [dry run]' if a.dry_run else ''))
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
