#!/usr/bin/env python3
"""5.62 / gateway firmware 1.3.0: internal RAM on the ESP32-S3 (the SLZB-06Mg26U fell to 4 KB with NimBLE,
Ethernet, a TLS session and the Wi-Fi sniffer).

Source checks (always):
  * no module object, big table or scratch buffer of the sketch is a static in internal RAM (.bss/.data): the
    modules' getters use bigStatic<T>(), the big globals are made on first use in PSRAM (core_mem.h), and the
    known scratch buffers (the persistent log's flush, the queue file copy, the store-and-forward walk, an IR
    raw code, the IR buttons) are PSRAM scratch;
  * malloc() above GW_MALLOC_PSRAM_ABOVE bytes goes to PSRAM from the END of setup() (after the network and the
    HTTPS server started - their drivers keep their internal memory as before);
  * every failed allocation is counted (heap_caps_register_failed_alloc_callback), internal RAM is sampled from
    loop() (mem::loop), NimBLE / the Wi-Fi radio / the sniffer / the BLE HID server measure what they take;
  * the Wi-Fi radio is parked (de-initialised) with "eth_first" while Ethernet carries the network, and core_net
    switches the driver by wifimode::radioOn();
  * a start that does not fit is refused: the registry asks fitsToStart() before switching a module on, the BLE
    modules and the HID remote answer with mem::fits(), the sniffer's mode with wifimode::RAM_SHORT;
  * the loop task's stack is GW_LOOP_STACK (10 KB), the long-poll waiter's GW_POLL_STACK;
  * JSON documents use jsonAlloc() (PSRAM).

Build checks (with --elf FILE, or ZIGMON_FW_ELF): the linked firmware's symbols in internal DRAM - no symbol of
the sketch (gw::) of 1 KB or more, and the sketch's DRAM in all below a budget.

    python3 test/review562_esp32_ram.py [--source-only] [--elf build/ZigmonGateway.ino.elf [--nm xtensa-esp-elf-nm]]
"""
import glob
import os
import re
import subprocess
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent
SK = HERE / 'esp32' / 'ZigmonGateway'
fails = []


def check(cond, what):
    if not cond:
        fails.append(what)
        print('  FAIL', what)


def src(name):
    return (SK / name).read_text()


def source_checks():
    print('source: no big statics in internal RAM, malloc to PSRAM after boot, the watch, parked Wi-Fi, refusals')
    mods = sorted(p.name for p in SK.glob('mod_*.cpp'))
    for m in mods:
        s = src(m)
        # a module getter that keeps its object as a function-local static in .bss
        bad = re.search(r'Module\* \w+Module\(\) \{\s*static \w+ m;\s*return &m;', s)
        check(not bad, '%s: its module object is a static in internal RAM (use bigStatic<T>())' % m)
    for m in ['mod_yeelock.cpp', 'mod_lightremote.cpp', 'mod_blesense.cpp', 'mod_blepresence.cpp', 'mod_ir.cpp',
              'mod_wifisniff.cpp', 'mod_led.cpp', 'mod_blehid.cpp', 'mod_rf433.cpp']:
        check('bigStatic<' in src(m), '%s: the module getter does not use bigStatic<T>()' % m)
    # the globals that were the biggest .bss/.data symbols
    gone = {
        'mod_wifisniff.cpp': r'^Db g_db;', 'core_efr32.cpp': r'^(efr::Spectrum g_spec|Status g_st|Rx g_rxq\[|Tx g_txq\[)',
        'core_ghupdate.cpp': r'^State g;', 'core_ota.cpp': r'^State g;', 'core_jobs.cpp': r'^static Job g_jobs\[',
        'api_zigmon.cpp': r'^static proto::ReplayRing g_replay;', 'mod_onewire.cpp': r'^OneWire g_ow;',
        'mod_localrules.cpp': r'^LocalRules g_rules;', 'mod_efr32radio.cpp': r'^Efr32Radio g_mod;', 'mod_i2c.cpp': r'^I2c g_i2c;',
    }
    for f, rx in gone.items():
        check(not re.search(rx, src(f), re.M), '%s: %s is a static in internal RAM again' % (f, rx))
        check('bigNew<' in src(f), '%s: not made with bigNew<T>()' % f)
    scratch = {
        'core_datafs.cpp': [r'static char out\[LOG_BUF\]', r'static uint8_t buf\[1024\]'],
        'core_saf.cpp': [r'static char buf\[Queue::MAX_LINE', r'static char one\[MAX_LINE'],
        'mod_ir.cpp': [r'static uint16_t us\[RAW_MAX\]', r'static uint8_t buf\[BUTTON_BYTES_MAX\]'],
    }
    for f, rxs in scratch.items():
        for rx in rxs:
            check(not re.search(rx, src(f)), '%s: the scratch buffer %s is in .bss again' % (f, rx))
    # no function-local or file static array of a literal 1 KB or more anywhere in the sketch
    for p in sorted(SK.glob('*.cpp')) + [SK / 'ZigmonGateway.ino']:
        for mm in re.finditer(r'^\s*static\s+(?:const\s+)?(?:u?int(?:8|16|32)_t|char)\s+(\w+)\[(\d+)\]\s*;', p.read_text(), re.M):
            check(int(mm.group(2)) < 1024, '%s: static %s[%s] in internal RAM' % (p.name, mm.group(1), mm.group(2)))
    # JSON documents in PSRAM
    for p in sorted(SK.glob('*.cpp')):
        for mm in re.finditer(r'^\s*JsonDocument\s+\w+\s*;', p.read_text(), re.M):
            check(False, '%s: a JsonDocument without jsonAlloc(): %s' % (p.name, mm.group(0).strip()))
    # malloc() to PSRAM, from the end of setup()
    mem = src('core_mem.cpp')
    check('heap_caps_malloc_extmem_enable(bytes)' in mem, 'core_mem.cpp: malloc threshold not set')
    ino = src('ZigmonGateway.ino')
    setup = ino[ino.index('void setup() {'):ino.index('void loop() {')]
    check('gw::mem::afterBoot();' in setup and setup.index('gw::https::begin()') < setup.index('gw::mem::afterBoot();'),
          'the .ino: mem::afterBoot() must come after the network and the HTTPS server started')
    check(setup.index('gw::mem::begin();') < setup.index('Serial.begin'), 'mem::begin() first in setup()')
    check('gw::mem::loop();' in ino[ino.index('void loop() {'):], 'the .ino: mem::loop() is not called from loop()')
    check(re.search(r'SET_LOOP_TASK_STACK_SIZE\(GW_LOOP_STACK\)', ino) is not None, 'the loop task stack is not GW_LOOP_STACK')
    cfg = src('gw_config.h')
    m = re.search(r'#define GW_MALLOC_PSRAM_ABOVE\s+(\d+)', cfg)
    check(m and 64 <= int(m.group(1)) <= 1024, 'GW_MALLOC_PSRAM_ABOVE: 64..1024')
    # (1.12.1) the WROOM-32 (no PSRAM) has its own, smaller one: 7 KB (it never used 6.8 KB of 10 KB); every other 10 KB
    m = re.search(r'#if GW_IS_WROOM32\s*\n#define GW_LOOP_STACK\s+(\d+)\s*[^\n]*\n#else\s*\n#define GW_LOOP_STACK\s+(\d+)', cfg) \
        or re.search(r'()#define GW_LOOP_STACK\s+(\d+)', cfg)
    check(m and int(m.group(2)) >= 10240 and (not m.group(1) or int(m.group(1)) >= 7168), 'GW_LOOP_STACK below 10 KB (7 KB on the WROOM-32)')
    m = re.search(r'#define GW_POLL_STACK\s+(\d+)', cfg)
    check(m and 4096 <= int(m.group(1)) < 6144, 'GW_POLL_STACK')
    check('GW_POLL_STACK' in src('core_events.cpp'), 'core_events.cpp: the waiter task does not use GW_POLL_STACK')
    diag = src('core_memdiag.cpp')
    check('heap_caps_register_failed_alloc_callback(onAllocFailed)' in diag, 'the failed-allocation callback is not registered')
    check('g_watch.sample(' in diag and 'declining(' in diag, 'internal RAM is not sampled over time')
    # what a start takes: measured where it happens
    for f, cost in [('core_ble.cpp', 'C_NIMBLE'), ('core_net.cpp', 'C_WIFI'), ('mod_wifisniff.cpp', 'C_SNIFFER'),
                    ('mod_blehid.cpp', 'C_HIDSERVER')]:
        check('mem::costAfter(memwatch::%s' % cost in src(f), '%s: does not measure %s' % (f, cost))
    # the refusals
    check('fitsToStart(why, sizeof why)' in src('core_registry.cpp'), 'the registry does not ask fitsToStart()')
    for f in ['mod_yeelock.cpp', 'mod_blesense.cpp', 'mod_blepresence.cpp', 'mod_blehid.cpp']:
        check(re.search(r'bool fitsToStart\(char\* why, size_t cap\) override', src(f)), '%s: no fitsToStart()' % f)
    check('mem::fits(memwatch::C_SNIFFER' in src('mod_wifisniff.cpp'), 'the sniffer starts into the last of internal RAM')
    st = src('core_settings.cpp')
    check('wifimode::RAM_SHORT' in st and 'f.ramShortBy' in st, 'the sniffer mode does not check internal RAM')
    net = src('core_net.cpp')
    check('wifimode::radioOn(r)' in net, 'core_net.cpp: the parked radio is not switched off')
    check('"wifi_parked"' in net, 'core_net.cpp: the status does not say parked')
    wm = src('core_wifimode.cpp')
    check('R_PARKED' in wm and 'eth::P_ETH_FIRST && ethStarted && ethUp && !chooserWifi' in wm, 'core_wifimode.cpp: no parked radio')
    js = src('web/app.js')
    check('st.wifi_parked' in js and 'm.failed' in js and 'm.lowest' in js, 'web/app.js: the parked radio / the RAM watch not shown')


def default_nm():
    for p in sorted(glob.glob(os.path.expanduser('~/.cache/zigmon-fw/data/packages/esp32/tools/esp-x32/*/bin/xtensa-esp-elf-nm'))):
        return p
    return None


# The S3's internal data RAM (DRAM) as the linker places .data/.bss.
DRAM_LO, DRAM_HI = 0x3FC88000, 0x3FD00000
GW_SYMBOL_MAX = 1024          # a sketch symbol this big belongs in PSRAM
GW_DRAM_BUDGET = 16 * 1024    # the sketch's own .data + .bss in DRAM, in all (62 KB in the first 1.3.0 build, 11 KB after)
ALLOWED = {
    # the 1-Wire / GPIO interrupt routines' counters (an IRAM ISR may run with the flash cache off)
}


def elf_checks(elf, nm):
    print('build: the sketch\'s symbols in internal DRAM (%s)' % elf)
    out = subprocess.check_output([nm, '-S', '-C', elf], text=True)
    total, big = 0, []
    for line in out.splitlines():
        p = line.split(None, 3)
        if len(p) < 4:
            continue
        try:
            a, s = int(p[0], 16), int(p[1], 16)
        except ValueError:
            continue
        if not (DRAM_LO <= a < DRAM_HI) or p[2].lower() not in 'bdgs' or 'gw::' not in p[3]:
            continue
        total += s
        if s >= GW_SYMBOL_MAX and p[3] not in ALLOWED:
            big.append((s, p[3]))
    for s, n in sorted(big, reverse=True):
        check(False, 'a %d-byte symbol of the sketch in internal DRAM: %s' % (s, n[:120]))
    print('  the sketch\'s DRAM: %d bytes in all (budget %d)' % (total, GW_DRAM_BUDGET))
    check(total <= GW_DRAM_BUDGET, 'the sketch holds %d bytes of internal DRAM (budget %d)' % (total, GW_DRAM_BUDGET))


def main():
    args = sys.argv[1:]
    source_checks()
    elf = os.environ.get('ZIGMON_FW_ELF')
    nm = None
    if '--elf' in args:
        elf = args[args.index('--elf') + 1]
    if '--nm' in args:
        nm = args[args.index('--nm') + 1]
    if elf and '--source-only' not in args:
        nm = nm or default_nm()
        if not nm:
            print('  (no xtensa-esp-elf-nm: the build checks are skipped)')
        else:
            elf_checks(elf, nm)
    if fails:
        print('%d failed' % len(fails))
        sys.exit(1)
    print('ok')


if __name__ == '__main__':
    main()
