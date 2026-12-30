#!/usr/bin/env python3
"""(gateway 1.11.2) Each gateway module's version (its version(), shown at the top right of its page) must change
when its code does. esp32/module_versions.json keeps, per module, the version and a hash of its files (mod_<id>.cpp
and the helpers that are only its own). check: a module whose files changed while its version did not fails ("bump
it"); a bumped module whose record was not updated fails too ("run update"). update: write the record anew.

    python3 tools/module_versions.py check
    python3 tools/module_versions.py update
"""
import glob
import hashlib
import json
import os
import re
import sys

HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SRC = os.path.join(HERE, 'esp32', 'ZigmonGateway')
REC = os.path.join(HERE, 'esp32', 'module_versions.json')
# the helpers a module owns, beside its own prefix (mod_<id>.cpp, <id>_*.cpp/.h)
EXTRA = {
    'blesniff': ['core_blesniffdb.*', 'ble_decode.*', 'ble_ident.*', 'ble_identjson.h'],
    'blesense': ['blesense_parse.*'],
    'blepresence': ['blepresence_logic.*'],
    'bleproxy': ['bleproxy_api.*'],
    'button': ['button_logic.*'],
    'gpio': ['gpio_logic.*'],
    'gpower': ['gp_logic.*'],
    'efr32radio': ['efr_*.*', 'efr32_fw.h'],
    'tiradio': ['ti_*.*'],
    'led': ['led_*.*'],
    'screen': ['core2_pinlock.h'],
    # (lock switch) the lock modules' shared item logic: a change bumps both
    'yeelock': ['lock_item*'],
    'tuyalock': ['lock_item*'],
}


def modules():
    out = {}
    for path in sorted(glob.glob(os.path.join(SRC, 'mod_*.cpp'))):
        mid = os.path.basename(path)[4:-4]
        m = re.search(r'version\(\)\s*const\s*override\s*\{\s*return\s*"([0-9.]+)"', open(path, encoding='utf-8').read())
        if not m:
            continue
        files = {path}
        for pat in ['%s_*.*' % mid] + EXTRA.get(mid, []):
            files.update(glob.glob(os.path.join(SRC, pat)))
        h = hashlib.sha256()
        for f in sorted(files):
            h.update(os.path.basename(f).encode() + b'\0' + open(f, 'rb').read() + b'\0')
        out[mid] = {'version': m.group(1), 'sha': h.hexdigest()[:16],
                    'files': sorted(os.path.basename(f) for f in files)}
    return out


def main():
    what = sys.argv[1] if len(sys.argv) > 1 else 'check'
    now = modules()
    if what == 'update':
        with open(REC, 'w') as fh:
            json.dump(now, fh, indent=1, sort_keys=True)
            fh.write('\n')
        print('module versions recorded: %d modules' % len(now))
        return 0
    try:
        rec = json.load(open(REC))
    except (OSError, ValueError):
        print('FAIL: no %s - run: python3 tools/module_versions.py update' % os.path.relpath(REC, HERE))
        return 1
    bad = 0
    for mid, m in sorted(now.items()):
        r = rec.get(mid)
        if r is None:
            print('FAIL: module %s is not recorded - run: python3 tools/module_versions.py update' % mid)
            bad += 1
        elif m['sha'] != r['sha'] and m['version'] == r['version']:
            print('FAIL: module %s changed (%s) but its version is still %s - bump version() in mod_%s.cpp'
                  % (mid, ', '.join(m['files']), m['version'], mid))
            bad += 1
        elif m['sha'] != r['sha'] or m['version'] != r['version']:
            print('FAIL: module %s is %s now, recorded %s - run: python3 tools/module_versions.py update'
                  % (mid, m['version'], r['version']))
            bad += 1
    if not bad:
        print('module versions: every changed module has a new version (%d modules)' % len(now))
    return 1 if bad else 0


if __name__ == '__main__':
    sys.exit(main())
