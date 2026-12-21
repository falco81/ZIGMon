#!/usr/bin/env python3
"""5.82.1 / gateway firmware 1.7.4: more internal RAM on the ESP32-C5 only.

The C5 has ~206 KB of internal RAM and Espressif's Arduino build for it keeps the Wi-Fi and lwIP buffers there
(no CONFIG_SPIRAM_TRY_ALLOCATE_WIFI_LWIP). So on the C5, and only there:
  * the HTTPS server's stack is 8 KB (10 KB elsewhere) - the number of HTTPS sessions stays 3 everywhere;
  * the long-poll waiter's stack (gw_poll, a task that never ends) is in PSRAM;
  * the Bluetooth proxy's task stack is in PSRAM (xTaskCreateWithCaps), and the task is not deleted by itself
    but parked and deleted from start()/loop() (vTaskDeleteWithCaps), as ESP-IDF asks;
  * gw_bproxy shows in `mem`'s stack list.
The values are read with the C++ preprocessor for each chip against tests/stubs, so a change that reaches
another chip fails here. The host syntax check (esp32/tests/run.sh) gets an ESP32-C5 pass.

Fails before: GW_HTTPD_STACK was 10240 on every chip, gw_poll and gw_bproxy had internal stacks, no C5 pass.
"""
import pathlib
import subprocess
import sys
import tempfile

HERE = pathlib.Path(__file__).resolve().parent.parent
SK = HERE / 'esp32' / 'ZigmonGateway'
ST = HERE / 'esp32' / 'tests' / 'stubs'
fails = []


def check(c, what):
    print(('ok    ' if c else 'FAIL  ') + what)
    if not c:
        fails.append(what)


def macros(target):
    with tempfile.NamedTemporaryFile('w', suffix='.cpp', delete=False) as f:
        f.write('#include "gw_config.h"\n'
                'int httpd = GW_HTTPD_STACK; int socks = GW_HTTPD_MAX_SOCKETS; int poll = GW_POLL_STACK;\n'
                'int loopst = GW_LOOP_STACK; int c5 = GW_C5_PSRAM_STACKS;\n')
        src = f.name
    out = subprocess.run(['g++', '-std=gnu++17', '-E', '-P', '-DESP_PLATFORM', '-DCONFIG_IDF_TARGET_%s=1' % target,
                          '-I', str(ST), '-I', str(SK), src], capture_output=True, text=True)
    pathlib.Path(src).unlink()
    if out.returncode:
        return {'error': out.stderr[:300]}
    vals = {}
    for line in out.stdout.splitlines():
        line = line.strip()
        if line.startswith('int '):
            for part in line[4:].rstrip(';').split(';'):
                if '=' in part:
                    k, v = part.replace('int ', '').split('=')
                    vals[k.strip()] = v.strip()
    return vals


c5 = macros('ESP32C5')
s3 = macros('ESP32S3')
c3 = macros('ESP32C3')
classic = macros('ESP32')
print('C5', c5)
print('S3', s3)
check(c5.get('httpd') == '8192' and c5.get('c5') == '1', 'C5: an 8 KB HTTPS stack, PSRAM stacks on')
for name, m in (('S3', s3), ('C3', c3), ('ESP32', classic)):
    check(m.get('httpd') == '10240' and m.get('c5') == '0', '%s: the HTTPS stack stays 10 KB, no C5 stacks: %s' % (name, m))
check(all(m.get('socks') == '3' for m in (c5, s3, c3, classic)), 'three HTTPS sessions on every chip, the C5 too')
check(all(m.get('poll') == c5.get('poll') and m.get('loopst') == c5.get('loopst') for m in (s3, c3, classic)),
      'the other stacks the same everywhere')

ev = (SK / 'core_events.cpp').read_text()
blk = ev[ev.index('void begin() {'):ev.index('uint32_t seq()')]
check('#  if GW_C5_PSRAM_STACKS' in blk and 'MALLOC_CAP_SPIRAM' in blk and 'xTaskCreateStatic(waiterTask, "gw_poll"' in blk
      and 'xTaskCreate(waiterTask, "gw_poll", GW_POLL_STACK' in blk, 'gw_poll: a PSRAM stack on the C5, the internal one otherwise and as the fallback')

px = (SK / 'mod_bleproxy.cpp').read_text()
st = px[px.index('bool start() override'):px.index('bool stop() override')]
check('#if GW_C5_PSRAM_STACKS' in st and 'xTaskCreateWithCaps(taskMain, "gw_bproxy", 6144' in st and 'MALLOC_CAP_SPIRAM' in st
      and st.count('"gw_bproxy", 6144') == 3, 'the proxy: a 6 KB PSRAM stack on the C5 (same size), the old xTaskCreate otherwise and as the fallback')
tm = px[px.index('static void taskMain(void* arg)'):px.index('int listenOn(')]
check('vTaskSuspend(nullptr)' in tm and 'vTaskDeleteWithCaps(h)' in tm and '__atomic_exchange_n(&capsTask_' in tm
      and 'void loop() override { if (ended_) reap(false); }' in tm,
      'the proxy task made with caps parks and is deleted from outside, by whichever of start()/loop() takes it')
check(tm.index('me->runTask();') < tm.index('me->capsTask_ == xTaskGetCurrentTaskHandle()'),
      'whether it was made with caps is read after its run (start() may set the handle after the task began)')

md = (SK / 'core_memdiag.cpp').read_text()
check('"gw_bproxy"' in md[md.index('kSystemTasks[]'):md.index('MAX_LINES')], 'gw_bproxy in mem\'s stack list')

run = (HERE / 'esp32' / 'tests' / 'run.sh').read_text()
check('${TARGETS:-ESP32S3 ESP32 ESP32C3 ESP32C5}' in run, 'the host syntax check has an ESP32-C5 pass')
sdk = (ST / 'sdkconfig.h').read_text()
check('CONFIG_IDF_TARGET_ESP32C5' in sdk and 'CONFIG_FREERTOS_UNICORE' in sdk[sdk.index('ESP32C5'):], 'the stub sdkconfig knows the C5 (single core, PSRAM stacks)')

print('FAILED: %d' % len(fails) if fails else 'all passed')
sys.exit(1 if fails else 0)
