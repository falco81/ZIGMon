#!/usr/bin/env python3
"""The weekly check for newer EFR32MG26 radio images (.github/workflows/radio-images.yml, tools/radio-images-update.py;
efr32/README.md "New radio images"), without the network:

  * the file names of darkxst/silabs-firmware-builder's SLZB-06Mg26 images parsed (EmberZNet version of the NCP and the
    router; OpenThread version, commit and SDK of the RCP), versions compared as numbers;
  * the checks: a damaged CRC, a bootloader upgrade, an image below 0x08006000, the wrong application type, metadata
    that contradicts the file name, a tiny file - refused, and nothing changes;
  * an update: newer images stored in esp32/dist (the one replaced removed) and pinned into
    efr32/third_party_images.json by their raw URL there, deterministic (two copies byte-identical), firmware.json and
    firmware.json.sig untouched; tools/esp32_fw_dist.py's dist check takes them, and refuses one damaged, missing or
    named by no pin; the same versions again (or another build of them, or an older one): no change at all;
  * our variant (efr32/manifests/slzb06Mg26_zigbee_router_64children.yaml): its defines within the SDK's ranges, the
    builder's router manifest otherwise; built when none is shipped or its manifest or SDK changed, never taken from a
    release; pinned under 'variants' (in radio_third_party with their "variant" at the next build-firmware.sh); a changed manifest of the same version taken;
  * the plan: build only what no release makes newer and whose manifest names another SDK than shipped (forced, or
    a builder commit built already); the release lookup (drafts and prereleases skipped, the newest per mode, a wrong
    digest refused);
  * the CLI's outputs (changed, branch, title) and the PR body (versions, sizes, SHA-256, source, "merge, then make a
    release to sign", the hardware warning);
  * the workflow: YAML parses, schedule + workflow_dispatch + push (the working branch, efr32/manifests and the
    workflow), the PR against the branch run from, firmware.json guarded, our manifests added to the build, permissions
    minimal (none at the top, contents/
    pull-requests write only where the PR is opened), every action pinned by a commit SHA, concurrency, timeouts,
    nothing signed, no secret but the run's own token.

    python3 test/review563_radio_images_watch.py
"""
import hashlib
import importlib.util
import json
import os
import re
import shutil
import struct
import subprocess
import sys
import tempfile
import zlib
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent
bad = []


def check(ok, what):
    if not ok:
        bad.append(what)
        print('  FAILED: ' + what)
    return ok


HELPER = HERE / 'tools' / 'radio-images-update.py'
WF = HERE / '.github' / 'workflows' / 'radio-images.yml'
if not check(HELPER.is_file() and WF.is_file(), 'tools/radio-images-update.py or .github/workflows/radio-images.yml missing'):
    print('\n%d FAILED' % len(bad))
    sys.exit(1)
spec = importlib.util.spec_from_file_location('radio_images_update', str(HELPER))
R = importlib.util.module_from_spec(spec)
spec.loader.exec_module(R)
dist = R.dist
W = Path(tempfile.mkdtemp(prefix='zigmon-rimg-'))


def tag(tid, body):
    return struct.pack('<II', tid, len(body)) + body


def make_gbl(app_type=1, n=40000, addr=0x08006000, bootloader=False, meta=None, seed=b'', crc_ok=True):
    out = tag(0x03A617EB, struct.pack('<II', 0x03000000, 0))
    out += tag(0xF40A0AF4, struct.pack('<III', app_type, 0x08000300, 0) + b'EmberZNet'.ljust(16, b'\0'))
    if meta is not None:
        out += tag(0xF60808F6, json.dumps(meta).encode())
    if bootloader:
        out += tag(0xF50909F5, struct.pack('<I', 0) + b'\0' * 64)
    img = (hashlib.sha256(seed).digest() * (n // 32 + 1))[:n]
    out += tag(0xFE0101FE, struct.pack('<I', addr) + img)
    out += struct.pack('<II', 0xFC0404FC, 4)
    crc = zlib.crc32(out) & 0xFFFFFFFF
    return out + struct.pack('<I', crc if crc_ok else crc ^ 1)


NCP = 'slzb06Mg26_zigbee_ncp_%s_sw_flow_115200.gbl'
RTR = 'slzb06Mg26_zigbee_router_%s_115200.gbl'
RCP = 'slzb06Mg26_openthread_rcp_%s_GitHub-55af6ce2c_gsdk_%s_460800.gbl'


def images(ncp='8.0.3.0', rtr='8.0.3.0', rcp='2.5.3.0', sdk='2024.6.3', seed=b''):
    return {NCP % ncp: make_gbl(1, meta={'fw_type': 'zigbee_ncp', 'ezsp_version': ncp, 'sdk_version': sdk,
                                         'baudrate': 115200}, seed=seed + b'n'),
            RTR % rtr: make_gbl(1, meta={'fw_type': 'zigbee_router', 'ezsp_version': rtr, 'sdk_version': sdk,
                                         'baudrate': 115200}, seed=seed + b'r'),
            RCP % (rcp, sdk): make_gbl(2, meta={'fw_type': 'openthread_rcp', 'sdk_version': sdk, 'baudrate': 460800,
                                                'ot_rcp_version': 'SL-OPENTHREAD/%s_GitHub-55af6ce2c' % rcp},
                                       seed=seed + b't')}


def put(d, files, release=None):
    d = Path(d)
    if d.exists():
        shutil.rmtree(str(d))
    d.mkdir(parents=True)
    for k, v in files.items():
        (d / k).write_bytes(v)
    if release:
        (d / 'release-source.json').write_text(json.dumps({k: {'kind': 'release', 'tag': release,
                                                               'page': 'https://github.com/%s/releases/tag/%s' % (R.BUILDER, release),
                                                               'url': 'https://github.com/%s/releases/download/%s/%s' % (R.BUILDER, release, k)}
                                                           for k in files}))
    return d


def repo(name, manifests=False):
    """A copy of the repository's files the helper touches, with nothing third-party shipped yet (and our variant
    manifests when asked)."""
    root = W / name
    (root / 'efr32').mkdir(parents=True)
    m = json.loads((HERE / 'efr32' / 'third_party_images.json').read_text())
    m['images'], m['variants'] = [], []
    (root / 'efr32' / 'third_party_images.json').write_text(json.dumps(m, indent=2, ensure_ascii=False) + '\n')
    shutil.copytree(str(HERE / 'esp32' / 'dist'), str(root / 'esp32' / 'dist'))
    for f in (root / 'esp32' / 'dist').glob('slzb06Mg26_*.gbl'):
        f.unlink()
    fw = root / 'esp32' / 'dist' / 'firmware.json'
    j = json.loads(fw.read_text())
    if j.pop('radio_third_party', None) is not None:
        fw.write_text(json.dumps(j, indent=1) + '\n')
    if manifests:
        shutil.copytree(str(HERE / 'efr32' / 'manifests'), str(root / 'efr32' / 'manifests'))
    return root


def snapshot(root):
    return {str(p.relative_to(root)): hashlib.sha256(p.read_bytes()).hexdigest() for p in sorted(root.rglob('*')) if p.is_file()}


# ---- names and versions
p = R.parse_name(NCP % '8.0.3.0')
check(p and p['mode'] == 'zigbee_ncp' and p['version'] == '8.0.3.0' and p['key'] == ((8, 0, 3, 0),), 'NCP name: %r' % p)
p = R.parse_name(RTR % '8.1.0.0')
check(p and p['mode'] == 'zigbee_router' and p['version'] == '8.1.0.0', 'router name: %r' % p)
p = R.parse_name(RCP % ('2.5.3.0', '2024.6.3'))
check(p and p['mode'] == 'thread_rcp' and p['version'] == '2.5.3.0' and p['sdk'] == '2024.6.3' and p['commit'] == '55af6ce2c'
      and p['key'] == ((2, 5, 3, 0), (2024, 6, 3)), 'RCP name: %r' % p)
p = R.parse_name('slzb06Mg26_openthread_rcp_2.6.0.0_gsdk_2025.6.2_460800.gbl')
check(p and p['version'] == '2.6.0.0' and p['commit'] == '' and p['sdk'] == '2025.6.2', 'RCP name without commit: %r' % p)
for name in ('slzb06Mg26_zigbee_ncp_8.0.3.0_hw_flow_115200.gbl', 'slzb06Mg26_zigbee_ncp_8.0.3.0_sw_flow_460800.gbl',
             'slzb06Mg24_zigbee_ncp_8.0.3.0_sw_flow_115200.gbl', 'slzb06Mg26_bootloader_2.4.2.gbl',
             'slzb06Mg26_openthread_rcp_2.5.3.0_GitHub-55af6ce2c_gsdk_2024.6.3_115200.gbl',
             '../slzb06Mg26_zigbee_router_8.0.3.0_115200.gbl', 'slzb06Mg26_zigbee_router_8.0.3.0_115200.gbl.zip'):
    check(R.parse_name(name) is None, 'taken as an image: %s' % name)
check(R.parse_name(NCP % '8.0.10.0')['key'] > R.parse_name(NCP % '8.0.9.0')['key'], 'versions compare as numbers')
check(R.parse_name(RCP % ('2.5.3.0', '2025.6.2'))['key'] > R.parse_name(RCP % ('2.5.3.0', '2024.6.3'))['key']
      and R.parse_name(RCP % ('2.6.0.0', '2024.6.3'))['key'] > R.parse_name(RCP % ('2.5.3.0', '2025.6.2'))['key'],
      'RCP: the OpenThread version first, then the SDK')
check(R.is_newer(((8, 0, 4, 0),), ((8, 0, 3, 0),)) and not R.is_newer(((8, 0, 3, 0),), ((8, 0, 3, 0),))
      and not R.is_newer(((8, 0, 2, 0),), ((8, 0, 3, 0),)) and R.is_newer(((8, 0, 2, 0),), None), 'is_newer')
check(R.entry_key({'mode': 'thread_rcp', 'version': '2.5.3.0', 'file': 'something.gbl'}) >
      R.parse_name(RCP % ('2.5.3.0', '2024.6.3'))['key'], 'an RCP pin without a known SDK: the same version is not newer')

# ---- the checks
good = images()
for name, data in good.items():
    try:
        R.verify(name, data)
    except ValueError as x:
        check(False, 'a good image refused: %s' % x)
refusals = [
    ('a damaged CRC', NCP % '8.0.4.0', make_gbl(1, crc_ok=False), 'CRC'),
    ('a bootloader upgrade', NCP % '8.0.4.0', make_gbl(1, bootloader=True), 'bootloader'),
    ('written into the bootloader', NCP % '8.0.4.0', make_gbl(1, addr=0x08000000), '0x08006000'),
    ('a Thread image as the NCP', NCP % '8.0.4.0', make_gbl(2), 'application type'),
    ('a Zigbee image as the RCP', RCP % ('2.6.0.0', '2024.6.3'), make_gbl(1), 'application type'),
    ('the router\'s metadata on the NCP', NCP % '8.0.4.0', make_gbl(1, meta={'fw_type': 'zigbee_router'}), 'fw_type'),
    ('another version in the metadata', NCP % '8.0.4.0', make_gbl(1, meta={'fw_type': 'zigbee_ncp', 'ezsp_version': '8.0.3.0'}), 'version'),
    ('another SDK in the metadata', RCP % ('2.6.0.0', '2025.6.2'), make_gbl(2, meta={'sdk_version': '2024.6.3'}), 'SDK'),
    ('another baud rate', NCP % '8.0.4.0', make_gbl(1, meta={'baudrate': 460800}), 'baud'),
    ('a tiny file', NCP % '8.0.4.0', make_gbl(1, n=100), 'bytes'),
    ('no GBL at all', NCP % '8.0.4.0', b'PK\x03\x04' + b'\0' * 40000, 'GBL'),
    ('an unknown name', 'firmware.gbl', make_gbl(1), 'file name'),
]
for what, name, data, words in refusals:
    try:
        R.verify(name, data)
        check(False, '%s taken' % what)
    except ValueError as x:
        check(words in str(x), '%s: %s' % (what, x))

# ---- an update from a release: stored in esp32/dist, pinned, deterministic, firmware.json untouched
r1, r2 = repo('a'), repo('b')
fw_before = (r1 / 'esp32' / 'dist' / 'firmware.json').read_bytes()
sig_before = (r1 / 'esp32' / 'dist' / 'firmware.json.sig').read_bytes()
inc = put(W / 'in-rel', good, release='20251124')
results = []
for root in (r1, r2):
    chosen, skipped, before = R.update(inc, root)
    results.append((sorted(chosen), skipped))
check(results[0] == results[1] and results[0][0] == sorted(R.MODES), 'the release update: %r' % (results,))
check(snapshot(r1) == snapshot(r2), 'two updates of two copies differ')
pins = json.loads((r1 / 'efr32' / 'third_party_images.json').read_text())
check([e['mode'] for e in pins['images']] == list(R.MODES) and pins['variants'] == [],
      'the pins: %r' % [e.get('mode') for e in pins['images']])
check(all(dist.third_party_problem(e) is None for e in pins['images']), 'a pin esp32_fw_dist refuses')
check([e['mode'] for e in dist.third_party_images(r1 / 'efr32')] == list(R.MODES), 'build-firmware.sh would not take the pins')
e = next(x for x in pins['images'] if x['mode'] == 'thread_rcp')
check(e['url'] == R.DIST_URL + RCP % ('2.5.3.0', '2024.6.3') and R.DIST_URL == dist.DIST_URL
      and e['version'] == '2.5.3.0' and e['sdk'] == '2024.6.3' and e['size'] == len(good[e['file']])
      and e['sha256'] == hashlib.sha256(good[e['file']]).hexdigest() and 'release 20251124' in e['origin'],
      'the RCP pin: %r' % e)
check(all((r1 / 'esp32' / 'dist' / n).read_bytes() == d for n, d in good.items()), 'the images are not in esp32/dist')
check((r1 / 'esp32' / 'dist' / 'firmware.json').read_bytes() == fw_before, 'firmware.json touched')
check((r1 / 'esp32' / 'dist' / 'firmware.json.sig').read_bytes() == sig_before, 'firmware.json.sig touched')
check((r1 / 'efr32' / 'third_party_images.json').read_text().endswith('}\n'), 'the pins do not end with a newline')
check(dist.third_party_dist_problems(r1 / 'esp32' / 'dist', r1 / 'efr32') == [],
      'the dist check refuses the shipped images: %r' % dist.third_party_dist_problems(r1 / 'esp32' / 'dist', r1 / 'efr32'))

# ---- the same versions again, another build of them, older ones: nothing changes
snap = snapshot(r1)
for what, files in (('the same images', good), ('another build of the same versions', images(seed=b'x')),
                    ('older versions', images('8.0.2.0', '8.0.2.0', '2.5.2.0', '2024.6.2'))):
    for rel in (None, '20251201'):
        chosen, skipped, _b = R.update(put(W / 'in-same', files, release=rel), r1)
        check(not chosen and snapshot(r1) == snap and len(skipped) == 3 and all('not newer' in s for s in skipped),
              '%s (%s): %r %r' % (what, rel or 'built', sorted(chosen), skipped))
# an RCP of the same OpenThread version but another commit: the same build, skipped
other_commit = {RCP.replace('55af6ce2c', 'abcdef123') % ('2.5.3.0', '2024.6.3'): make_gbl(2, seed=b'c')}
chosen, skipped, _b = R.update(put(W / 'in-commit', other_commit), r1)
check(not chosen and snapshot(r1) == snap, 'another commit of the same RCP taken: %r' % skipped)

# ---- a refused image changes nothing (and a good one beside it still goes)
chosen, skipped, _b = R.update(put(W / 'in-bad', {NCP % '8.0.4.0': make_gbl(1, crc_ok=False)}), r1)
check(not chosen and snapshot(r1) == snap and skipped and 'refused' in skipped[0], 'a bad image: %r' % skipped)

# ---- a newer NCP built here: stored in esp32/dist; then a newer one replaces it (the old file removed)
built = {NCP % '8.0.4.0': make_gbl(1, meta={'fw_type': 'zigbee_ncp', 'ezsp_version': '8.0.4.0'}, seed=b'4'),
         NCP % '8.0.3.5': make_gbl(1, seed=b'35'),
         RTR % '8.0.3.0': make_gbl(1, seed=b'rr')}
chosen, skipped, _b = R.update(put(W / 'in-build', built), r1, provenance={'builder_commit': 'f' * 40, 'build_run': 'https://example.invalid/run/1'})
pins = json.loads((r1 / 'efr32' / 'third_party_images.json').read_text())
e = next(x for x in pins['images'] if x['mode'] == 'zigbee_ncp')
check(sorted(chosen) == ['zigbee_ncp'] and chosen['zigbee_ncp']['version'] == '8.0.4.0', 'the built NCP: %r %r' % (sorted(chosen), skipped))
check(e['url'] == R.DIST_URL + NCP % '8.0.4.0' and (r1 / 'esp32' / 'dist' / (NCP % '8.0.4.0')).read_bytes() == built[NCP % '8.0.4.0']
      and ('f' * 40) in e['origin'], 'the built NCP pin: %r' % e)
check([x['mode'] for x in pins['images']] == list(R.MODES), 'the pin replaced in place: %r' % [x['mode'] for x in pins['images']])
check((r1 / 'esp32' / 'dist' / 'firmware.json').read_bytes() == fw_before, 'firmware.json touched by the build')
newer = {NCP % '8.1.0.0': make_gbl(1, seed=b'81')}
chosen, skipped, _b = R.update(put(W / 'in-81', newer, release='20260105'), r1)
check(sorted(chosen) == ['zigbee_ncp'] and not (r1 / 'esp32' / 'dist' / (NCP % '8.0.4.0')).exists()
      and (r1 / 'esp32' / 'dist' / (NCP % '8.1.0.0')).is_file(), 'the 8.0.4.0 file not replaced by 8.1.0.0')
e = next(x for x in json.loads((r1 / 'efr32' / 'third_party_images.json').read_text())['images'] if x['mode'] == 'zigbee_ncp')
check(e['url'] == R.DIST_URL + NCP % '8.1.0.0' and dist.third_party_dist_problems(r1 / 'esp32' / 'dist', r1 / 'efr32') == [],
      'after the replacement: %r' % e['url'])

# ---- the dist check: a shipped image not as pinned, one no pin names, one missing
d1 = r1 / 'esp32' / 'dist'
keep = (d1 / (NCP % '8.1.0.0')).read_bytes()
(d1 / (NCP % '8.1.0.0')).write_bytes(keep[:-1] + bytes([keep[-1] ^ 1]))
check(any(NCP % '8.1.0.0' in x and 'pinned' in x for x in dist.third_party_dist_problems(d1, r1 / 'efr32')),
      'a damaged shipped image: %r' % dist.third_party_dist_problems(d1, r1 / 'efr32'))
(d1 / (NCP % '8.1.0.0')).unlink()
check(any('missing' in x for x in dist.third_party_dist_problems(d1, r1 / 'efr32')), 'a missing shipped image')
(d1 / (NCP % '8.1.0.0')).write_bytes(keep)
(d1 / (RTR % '7.4.0.0')).write_bytes(make_gbl(1))
check(any('no pin names' in x and RTR % '7.4.0.0' in x for x in dist.third_party_dist_problems(d1, r1 / 'efr32')), 'a stray image')
(d1 / (RTR % '7.4.0.0')).unlink()
check(dist.third_party_dist_problems(d1, r1 / 'efr32') == [], 'the dist check after the repairs')
dsrc = (HERE / 'tools' / 'esp32_fw_dist.py').read_text()
check('third_party_dist_problems(dist, efr)' in dsrc and 'they are pinned, never stored here' not in dsrc,
      'esp32_fw_dist.check() still refuses shipped third-party images')

# ---- a dry run changes nothing
snap = snapshot(r1)
chosen, _s, _b = R.update(put(W / 'in-dry', {RTR % '8.2.0.0': make_gbl(1, seed=b'82')}), r1, dry_run=True)
check(sorted(chosen) == ['zigbee_router'] and snapshot(r1) == snap, 'a dry run changed something')

# ---- choose: the newest of several; a release before a build of the same version
cands = [dict(R.verify(n, d), name=n, path=None, source={'kind': k}) for n, d, k in
         ((RTR % '8.3.0.0', make_gbl(1, seed=b'a'), 'build'), (RTR % '8.3.0.0', make_gbl(1, seed=b'b'), 'release'),
          (RTR % '8.2.9.0', make_gbl(1, seed=b'c'), 'release'))]
c = R.choose(cands, r1)
check(list(c) == ['zigbee_router'] and c['zigbee_router']['version'] == '8.3.0.0' and c['zigbee_router']['source']['kind'] == 'release',
      'choose: %r' % {m: (x['version'], x['source']) for m, x in c.items()})

# ---- the plan
builder = W / 'builder' / 'manifests' / 'smlight'
builder.mkdir(parents=True)
for mode, rel in R.MANIFESTS.items():
    (W / 'builder' / rel).write_text('name: x\nsdk: "simplicity_sdk:2024.6.3"\ntoolchain: "12.2.1.20221205"\n')
r3 = repo('c')
R.update(put(W / 'in-rel', good, release='20251124'), r3)
empty = put(W / 'in-empty', {})
pl = R.plan(empty, W / 'builder', r3)
check(pl['build_manifests'] == [] and not pl['need_build'], 'the SDK shipped: nothing to build: %r' % pl)
pl = R.plan(empty, W / 'builder', r3, force=True)
check(pl['build_manifests'] == [R.MANIFESTS[m] for m in R.MODES], 'forced: %r' % pl)
for mode, rel in R.MANIFESTS.items():
    (W / 'builder' / rel).write_text('name: x\nsdk: "simplicity_sdk:2025.6.2"\n')
pl = R.plan(empty, W / 'builder', r3)
check(pl['build_manifests'] == [R.MANIFESTS[m] for m in R.MODES] and pl['sdk'] == ['2025.6.2'], 'a newer SDK: %r' % pl)
pl = R.plan(put(W / 'in-relnew', {NCP % '8.2.0.0': make_gbl(1, seed=b'p')}), W / 'builder', r3)
check(pl['build_manifests'] == [R.MANIFESTS['zigbee_router'], R.MANIFESTS['thread_rcp']], 'a release has the NCP: %r' % pl)
r4 = repo('d')                                            # nothing shipped (the SDK not known)
pl = R.plan(empty, W / 'builder', r4)
check(len(pl['build_manifests']) == 3, 'nothing shipped: build all: %r' % pl)
pl = R.plan(empty, W / 'builder', r4, built_marker=True)
check(pl['build_manifests'] == [], 'this builder commit built already: %r' % pl)
(W / 'builder' / R.MANIFESTS['thread_rcp']).unlink()
pl = R.plan(empty, W / 'builder', r4)
check(R.MANIFESTS['thread_rcp'] not in pl['build_manifests'], 'a manifest the builder lacks is built: %r' % pl)

# ---- our variant: efr32/manifests/slzb06Mg26_zigbee_router_64children.yaml
VMAN = HERE / 'efr32' / 'manifests' / 'slzb06Mg26_zigbee_router_64children.yaml'
VAR = 'slzb06Mg26_zigbee_router_64children_%s_115200.gbl'
p = R.parse_name(VAR % '8.0.3.0')
check(p and p['mode'] == 'zigbee_router' and p['variant'] == '64children' and p['kind'] == 'zigbee_router/64children'
      and p['version'] == '8.0.3.0', 'the variant name: %r' % p)
check(R.parse_name(RTR % '8.0.3.0')['variant'] == '' and R.parse_name('slzb06Mg26_zigbee_router_64_8.0.3.0_115200.gbl') is None,
      'a variant needs a letter')
check(R.parse_name('slzb06Mg26_openthread_rcp_ftd_2.5.3.0_GitHub-55af6ce2c_gsdk_2024.6.3_460800.gbl')['kind'] == 'thread_rcp/ftd',
      'an RCP variant')
if check(VMAN.is_file(), 'efr32/manifests/slzb06Mg26_zigbee_router_64children.yaml missing'):
    import yaml
    vm = yaml.safe_load(VMAN.read_text())
    cd = vm.get('c_defines') or {}
    sd = vm.get('slcp_defines') or {}
    # (the first run on GitHub: the builder aborted with "Defines were unused" for the address table as a c_define -
    # the router's config headers do not have it; it is a project define, as in the builder's NCP manifests)
    check('SL_ZIGBEE_ADDRESS_TABLE_SIZE' not in cd and 1 <= sd.get('SL_ZIGBEE_ADDRESS_TABLE_SIZE', 0) <= 256,
          'the address table goes to slcp_defines: %r / %r' % (cd, sd))
    # the ranges of Simplicity SDK's config/sl_zigbee_pro_stack_config.h (component zigbee_pro_stack)
    check(cd.get('SL_ZIGBEE_MAX_END_DEVICE_CHILDREN') == 64 and cd.get('SL_ZIGBEE_NEIGHBOR_TABLE_SIZE') in (16, 26)
          and 15 <= cd.get('SL_ZIGBEE_BROADCAST_TABLE_SIZE', 0) <= 254
          and 1 <= cd.get('SL_ZIGBEE_APS_UNICAST_MESSAGE_COUNT', 0) <= 255, 'the variant defines: %r' % cd)
    check(vm.get('base_project') == 'src/zigbee_router' and vm.get('gbl', {}).get('fw_type') == 'zigbee_router'
          and vm.get('filename') == '{manifest_name}_{ezsp_version}_{baudrate}' and R.manifest_sdk(VMAN) == '2024.6.3',
          'the variant manifest: %r' % {k: vm.get(k) for k in ('base_project', 'gbl', 'filename', 'sdk')})
    up = Path('/home/user/darkxst/silabs-firmware-builder/manifests/smlight/slzb06Mg26_zigbee_router.yaml')
    if up.is_file():                                      # the builder's own router manifest, when a clone is here
        um = yaml.safe_load(up.read_text())
        ours = {k: v for k, v in vm.items() if k not in ('name', 'c_defines', 'slcp_defines')}
        check(ours == {k: v for k, v in um.items() if k not in ('name', 'c_defines')}
              and {k: v for k, v in cd.items() if not k.startswith(('SL_ZIGBEE_MAX_END', 'SL_ZIGBEE_NEIGHBOR', 'SL_ZIGBEE_ADDRESS',
                                                                    'SL_ZIGBEE_BROADCAST', 'SL_ZIGBEE_APS_UNICAST'))}
              == um['c_defines'], 'the variant differs from the builder\'s router manifest beyond its name and five defines')
rv = repo('v', manifests=True)
vk = 'zigbee_router/64children'
check(list(R.variant_manifests(rv)) == [vk], 'the variant manifests: %r' % R.variant_manifests(rv))
for mode, rel in R.MANIFESTS.items():
    (W / 'builder' / rel).write_text('name: x\nsdk: "simplicity_sdk:2024.6.3"\n')
vpath = '%s/%s' % (R.MANIFEST_DIR, VMAN.name)
pl = R.plan(empty, W / 'builder', rv, built_marker=True)
check(pl['build_manifests'] == [vpath] and pl['why'][vk] == 'no build of it is shipped' and not pl['standard_build'],
      'no variant shipped: it is built: %r' % pl)
pl = R.plan(put(W / 'in-vrel', {VAR % '9.0.0.0': make_gbl(1, seed=b'vr')}, release='20260201'), W / 'builder', rv, built_marker=True)
check(vpath in pl['build_manifests'], 'a release named like the variant spares its build: %r' % pl)
vimg = {VAR % '8.0.3.0': make_gbl(1, meta={'fw_type': 'zigbee_router', 'ezsp_version': '8.0.3.0', 'sdk_version': '2024.6.3'}, seed=b'v1')}
fwv = (rv / 'esp32' / 'dist' / 'firmware.json').read_bytes()
chosen, skipped, _b = R.update(put(W / 'in-var', vimg), rv, provenance={'builder_commit': 'b' * 40})
pins = json.loads((rv / 'efr32' / 'third_party_images.json').read_text())
ve = pins['variants'][0] if pins['variants'] else {}
check(list(chosen) == [vk] and pins['images'] == [] and len(pins['variants']) == 1, 'the variant update: %r %r' % (list(chosen), skipped))
check(ve.get('mode') == 'zigbee_router' and ve.get('variant') == '64children' and ve.get('version') == '8.0.3.0'
      and ve.get('product') == 'EmberZNet router (64children)' and ve.get('url') == R.DIST_URL + VAR % '8.0.3.0'
      and ve.get('sdk') == '2024.6.3' and ve.get('manifest') == 'efr32/manifests/' + VMAN.name
      and ve.get('manifest_sha256') == hashlib.sha256(VMAN.read_bytes()).hexdigest()
      and dist.third_party_problem(ve) is None, 'the variant pin: %r' % ve)
check((rv / 'esp32' / 'dist' / (VAR % '8.0.3.0')).read_bytes() == vimg[VAR % '8.0.3.0'], 'the variant is not in esp32/dist')
# (variants) a variant goes into firmware.json's radio_third_party too, as a pin of its own (its variant and words; the
# gateway takes several per mode), at the next tools/build-firmware.sh
tpv = dist.third_party_images(rv / 'efr32')
check(len(tpv) == 1 and tpv[0].get('variant') == '64children' and tpv[0].get('variant_label') == '64 children' and
      tpv[0].get('product') == 'EmberZNet router' and 'url' not in tpv[0] and tpv[0].get('third_party') is True,
      'the variant as radio_third_party carries it: %r' % tpv)
check((rv / 'esp32' / 'dist' / 'firmware.json').read_bytes() == fwv, 'firmware.json touched by the variant')
check(dist.third_party_dist_problems(rv / 'esp32' / 'dist', rv / 'efr32') == [], 'the dist check refuses the variant')
pl = R.plan(empty, W / 'builder', rv, built_marker=True)
check(pl['build_manifests'] == [] and 'already' in pl['why'][vk], 'the variant built from this manifest is built again: %r' % pl)
pl = R.plan(empty, W / 'builder', rv, force=True)
check(vpath in pl['build_manifests'] and pl['standard_build'], 'forced: %r' % pl)
snap = snapshot(rv)
chosen, skipped, _b = R.update(put(W / 'in-var2', {VAR % '8.0.3.0': make_gbl(1, seed=b'v2')}), rv)
check(not chosen and snapshot(rv) == snap, 'the same variant version, same manifest: taken: %r' % skipped)
vman_rv = rv / 'efr32' / 'manifests' / VMAN.name
vman_rv.write_text(vman_rv.read_text().replace('SL_ZIGBEE_APS_UNICAST_MESSAGE_COUNT: 32', 'SL_ZIGBEE_APS_UNICAST_MESSAGE_COUNT: 40'))
pl = R.plan(empty, W / 'builder', rv, built_marker=True)
check(pl['build_manifests'] == [vpath] and pl['why'][vk] == 'its manifest changed', 'a changed manifest is not built: %r' % pl)
chosen, skipped, _b = R.update(put(W / 'in-var3', {VAR % '8.0.3.0': make_gbl(1, seed=b'v3')}), rv)
pins = json.loads((rv / 'efr32' / 'third_party_images.json').read_text())
check(list(chosen) == [vk] and len(pins['variants']) == 1
      and pins['variants'][0]['manifest_sha256'] == hashlib.sha256(vman_rv.read_bytes()).hexdigest(),
      'a changed manifest of the same version not taken: %r' % skipped)
b1, t1 = R.branch_and_title(chosen)
check(b1.startswith('radio-images/router-64children-8.0.3.0-') and t1 == 'EFR32MG26 radio images: router 64children 8.0.3.0',
      'the variant branch and title: %s / %s' % (b1, t1))
for mode, rel in R.MANIFESTS.items():
    (W / 'builder' / rel).write_text('name: x\nsdk: "simplicity_sdk:2024.6.3"\n')
vman_rv.write_text(vman_rv.read_text().replace('simplicity_sdk:2024.6.3', 'simplicity_sdk:2025.6.2'))
pins['variants'][0]['manifest_sha256'] = hashlib.sha256(vman_rv.read_bytes()).hexdigest()
(rv / 'efr32' / 'third_party_images.json').write_text(json.dumps(pins, indent=2) + '\n')
pl = R.plan(empty, W / 'builder', rv, built_marker=True)
check(pl['build_manifests'] == [vpath] and 'SDK 2025.6.2' in pl['why'][vk], 'a new SDK of the variant is not built: %r' % pl)
chosen, skipped, _b = R.update(put(W / 'in-var4', {'slzb06Mg26_zigbee_router_other_8.0.3.0_115200.gbl': make_gbl(1)}), rv)
check(not chosen and 'no manifest' in ' '.join(skipped), 'a variant without its manifest: %r' % skipped)
for mode, rel in R.MANIFESTS.items():                    # the builder as the CLI checks below expect it
    (W / 'builder' / rel).write_text('name: x\nsdk: "simplicity_sdk:2025.6.2"\n')
(W / 'builder' / R.MANIFESTS['thread_rcp']).unlink()

# ---- the release lookup
asset = lambda n, d, digest=None: {'name': n, 'size': len(d), 'browser_download_url': 'https://github.com/x/releases/download/t/' + n,
                                   'digest': digest or 'sha256:' + hashlib.sha256(d).hexdigest()}
newer = images('8.1.0.0', '8.1.0.0', '2.6.0.0', '2025.6.2', seed=b'new')
older = images('8.0.3.0', '8.0.3.0', '2.5.3.0', '2024.6.3')
rels = [{'tag_name': 'draft', 'draft': True, 'assets': [asset(n, d) for n, d in newer.items()]},
        {'tag_name': 'pre', 'prerelease': True, 'assets': [asset(n, d) for n, d in newer.items()]},
        {'tag_name': '20260110', 'html_url': 'https://github.com/x/releases/tag/20260110',
         'assets': [asset(n, d) for n, d in newer.items() if 'ncp' in n] + [asset('README.md', b'x')]},
        {'tag_name': '20251124', 'assets': [asset(n, d) for n, d in older.items()]}]
blobs = {a['browser_download_url']: (newer.get(a['name']) or older.get(a['name'])) for r in rels for a in r['assets'] if a['name'].endswith('.gbl')}
asked = []


def fake_get(url, token=None, accept=None):
    asked.append(url)
    if url.startswith(R.API):
        return json.dumps(rels).encode()
    return blobs[url]


src = R.fetch_release(W / 'fetched', get=fake_get)
check(sorted(src) == sorted([NCP % '8.1.0.0', RTR % '8.0.3.0', RCP % ('2.5.3.0', '2024.6.3')]), 'the release pick: %r' % sorted(src))
check(src[NCP % '8.1.0.0']['tag'] == '20260110' and src[RTR % '8.0.3.0']['tag'] == '20251124', 'the tags: %r' % src)
check((W / 'fetched' / (NCP % '8.1.0.0')).read_bytes() == newer[NCP % '8.1.0.0'] and (W / 'fetched' / 'release-source.json').is_file(),
      'the download')
check(not any('draft' in u or u.endswith('README.md') for u in asked), 'a draft or a non-image fetched: %r' % asked)
rels[2]['assets'][0]['digest'] = 'sha256:' + '0' * 64
try:
    R.fetch_release(W / 'fetched2', get=fake_get)
    check(False, 'a wrong digest taken')
except ValueError as x:
    check('SHA-256' in str(x), 'a wrong digest: %s' % x)


def broken_get(url, token=None, accept=None):
    raise OSError('no network')


check(R.fetch_release(W / 'fetched3', get=broken_get) == {}, 'the API not reachable is not "no build"')

# ---- the CLI: outputs and the PR body
r5 = repo('e')
out = W / 'gh-output'
body = W / 'body.md'
res = subprocess.run([sys.executable, '-I', str(HELPER), '--root', str(r5), 'update', '--incoming', str(W / 'fetched'),
                      '--body', str(body), '--builder-commit', 'a' * 40], capture_output=True, text=True,
                     env=dict(os.environ, GITHUB_OUTPUT=str(out)))
check(res.returncode == 0, 'the CLI update: %s %s' % (res.stdout, res.stderr))
o = dict(line.split('=', 1) for line in out.read_text().splitlines()) if out.is_file() else {}
check(o.get('changed') == 'true' and o.get('branch') == 'radio-images/ncp-8.1.0.0-router-8.0.3.0-rcp-2.5.3.0-2024.6.3'
      and o.get('title') == 'EFR32MG26 radio images: NCP 8.1.0.0, router 8.0.3.0, RCP 2.5.3.0 (SDK 2024.6.3)', 'outputs: %r' % o)
check(re.match(r'^[A-Za-z0-9._/-]+$', o.get('branch', '')), 'the branch name')
b = body.read_text() if body.is_file() else ''
for words in ('merge, then make a release to sign', 'Nothing is signed here', 'community builds', 'Zigbee2MQTT',
              hashlib.sha256(newer[NCP % '8.1.0.0']).hexdigest(), '%d bytes' % len(newer[NCP % '8.1.0.0']),
              'release 20260110', '8.1.0.0'):
    check(words.lower() in b.lower(), 'the PR body lacks %r' % words)
out.unlink()
res = subprocess.run([sys.executable, '-I', str(HELPER), '--root', str(r5), 'update', '--incoming', str(W / 'fetched')],
                     capture_output=True, text=True, env=dict(os.environ, GITHUB_OUTPUT=str(out)))
check(res.returncode == 0 and out.read_text().strip() == 'changed=false', 'the second run: %r %r' % (res.stdout, out.read_text()))
res = subprocess.run([sys.executable, '-I', str(HELPER), '--root', str(r5), 'plan', '--incoming', str(empty),
                      '--builder', str(W / 'builder')], capture_output=True, text=True, env=dict(os.environ, GITHUB_OUTPUT=str(out)))
o = dict(line.split('=', 1) for line in out.read_text().splitlines()[1:])
# the NCP shipped now (8.1.0.0) was built with SDK 2025.6.2 as the manifest names, the router (8.0.3.0) with 2024.6.3
check(res.returncode == 0 and json.loads(o.get('build_manifests', 'null')) == [R.MANIFESTS['zigbee_router']]
      and o.get('need_build') == 'true', 'the plan outputs: %r %s' % (o, res.stderr))

# ---- the workflow
try:
    import yaml
    wf = yaml.safe_load(WF.read_text())
except ImportError:
    wf = None
    check(False, 'python yaml is not installed')
if wf:
    on = wf.get('on', wf.get(True))
    check(isinstance(on, dict) and set(on) == {'schedule', 'workflow_dispatch', 'push'}, 'triggers: %r' % on)
    push = (on or {}).get('push') or {}
    check(push.get('branches') == ['claude/adoring-bell-mrcunj']
          and sorted(push.get('paths') or []) == ['.github/workflows/radio-images.yml', 'efr32/manifests/**'],
          'the push trigger: %r' % push)
    crons = [s.get('cron') for s in on.get('schedule') or []]
    check(len(crons) == 1 and re.match(r'^\d+ \d+ \* \* [0-6]$', crons[0] or ''), 'once a week: %r' % crons)
    check(wf.get('permissions') == {}, 'top-level permissions: %r' % wf.get('permissions'))
    check(isinstance(wf.get('concurrency'), dict) and wf['concurrency'].get('group'), 'no concurrency group')
    writers = []
    for name, job in wf['jobs'].items():
        perms = job.get('permissions')
        check(isinstance(perms, dict) and set(perms) <= {'contents', 'pull-requests'}, '%s permissions: %r' % (name, perms))
        if any(v == 'write' for v in (perms or {}).values()):
            writers.append(name)
        check(isinstance(job.get('timeout-minutes'), int) and job['timeout-minutes'] <= 180, '%s has no timeout' % name)
        for st in job.get('steps') or []:
            if 'uses' in st:
                check(re.match(r'^[A-Za-z0-9_.-]+/[A-Za-z0-9_./-]+@[0-9a-f]{40}$', st['uses']), 'not pinned by SHA: %s' % st['uses'])
    check(len(writers) == 1 and wf['jobs'][writers[0]]['permissions'] == {'contents': 'write', 'pull-requests': 'write'},
          'write permissions: %r' % writers)
    text = WF.read_text()
    runs = '\n'.join(st.get('run', '') for job in wf['jobs'].values() for st in job.get('steps') or [])
    check('secrets.' not in text and 'openssl' not in runs and 'make-release' not in runs and 'build-firmware' not in runs,
          'the workflow signs or uses a secret')
    pr = wf['jobs']['pull-request']
    env = {k: v for st in pr['steps'] for k, v in (st.get('env') or {}).items()}
    check(env.get('BASE') == '${{ github.ref_name }}', 'the PR does not target the branch the run was started from: %r' % env.get('BASE'))
    check("git diff --quiet -- esp32/dist/firmware.json esp32/dist/firmware.json.sig" in runs
          and 'git add -A efr32/third_party_images.json esp32/dist' in runs, 'no guard on firmware.json')
    b = wf['jobs']['build']
    check(any('.zigmon/efr32/manifests/*.yaml manifests/smlight/' in st.get('run', '') for st in b['steps'])
          and any((st.get('with') or {}).get('sparse-checkout') == 'efr32/manifests' for st in b['steps']),
          'the build does not add our manifests')
    check('tools/radio-images-update.py' in text and 'gh pr list' in text and '--state all' in text, 'no duplicate check')
    check('ghcr.io' in text and "hashFiles('.builder/Dockerfile')" in text and 'cut -c-16' in text,
          'the container tag not as the builder computes it')
    check('Allow GitHub Actions to create and approve pull' in text, 'the repository setting not named')
    readme = ' '.join((HERE / 'efr32' / 'README.md').read_text().split())
    check('## New radio images' in readme and 'Allow GitHub Actions to create and approve pull requests' in readme,
          'efr32/README.md has no "New radio images" section')

if bad:
    print('\n%d FAILED' % len(bad))
    sys.exit(1)
print('\nall good')
print(W) if os.environ.get('KEEP') else shutil.rmtree(str(W), ignore_errors=True)
