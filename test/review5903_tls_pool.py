"""(5.90.3 / gateway 1.12.2) On a board without PSRAM (the ESP32-WROOM-32) a TLS session needs two record buffers
of about 16.7 KB each. Taken from the heap while the gateway runs, they rarely found a free block that big once
Wi-Fi and the modules had cut the heap up: "an allocation of 16717 bytes failed in task httpd", the session failed
and the browser or ZIGMon saw "connection reset" - the gateway's page lagged and kept dropping. The buffers for one
session are now taken first thing at boot and handed to mbedTLS (two sessions' worth left Wi-Fi 1 KB on the
hardware); the HTTPS server takes one session, keeps it alive, and another connection takes over the idle one."""
import os, re, sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
GW = os.path.join(ROOT, 'esp32', 'ZigmonGateway')
fails = []


def check(cond, what):
    print(('ok    ' if cond else 'FAIL  ') + what)
    if not cond:
        fails.append(what)


md = open(os.path.join(GW, 'core_memdiag.cpp')).read()
slot = re.search(r'TLS_SLOT = (\d+);', md)
smin = re.search(r'TLS_SLOT_MIN = (\d+);', md)
check(slot is not None and smin is not None and int(smin.group(1)) <= 16717 <= int(slot.group(1)),
      'a kept slot fits a 16 717-byte record buffer (the size the log showed failing)')
check(smin is not None and int(smin.group(1)) > 8192, 'only record buffers take a slot, not the small allocations')
m = re.search(r'static void poolBegin\(\) \{(.*?)\n\}', md, re.S)
pb = m.group(1) if m else ''
check(re.search(r'TLS_SLOTS_MAX = 2;', md) is not None and 'i < TLS_SLOTS_MAX' in pb,
      'buffers for one session: those of two left Wi-Fi 1 KB on the hardware')
check('mbedtls_platform_set_calloc_free(poolCalloc, poolFree)' in pb, 'mbedTLS allocates through the kept slots')
check('g_slots &= ~1;' in pb, 'whole sessions only (two buffers each)')
check('heap_caps_free(g_slot[i])' in pb, 'the slots go back to the heap when the hook is refused')
m = re.search(r'static void\* poolCalloc\(size_t n, size_t size\) \{(.*?)\n\}', md, re.S)
pc = m.group(1) if m else ''
check('n > SIZE_MAX / size' in pc and 'memset(got, 0, t)' in pc and 'heap_caps_calloc(n, size, MALLOC_CAP_INTERNAL' in pc,
      'calloc: overflow refused, a slot zeroed, anything else from internal RAM')
check('portENTER_CRITICAL(&g_slotMux)' in pc, 'slots are taken under a lock (several tasks use TLS)')
m = re.search(r'static void poolFree\(void\* p\) \{(.*?)\n\}', md, re.S)
pf = m.group(1) if m else ''
check('g_slotUsed[i] = false;' in pf and pf.rstrip().endswith('heap_caps_free(p);'),
      'free: a slot is marked free, never handed to the heap; anything else is freed')
m = re.search(r'void begin\(\) \{(.*?)\n\}', md, re.S)
bg = m.group(1) if m else ''
check(re.search(r'if \(havePsram\(\)\) \{.*?\} else \{\s*poolBegin\(\);\s*\}', bg, re.S) is not None,
      'only boards without PSRAM keep slots (PSRAM boards keep TLS in PSRAM)')
check('memwatch::low(s.intFree, s.intLargest, g_tlsPsram || tlsSessionsKept() > 0)' in md,
      'the low-RAM warning knows TLS has its memory already')
check('o["tls_kept"]' in md and 'o["tls_in_use"]' in md, 'the System page gets the kept and used sessions')

ino = open(os.path.join(GW, 'ZigmonGateway.ino')).read()
check(ino.find('gw::mem::begin();') < ino.find('gw::net::begin();') < ino.find('gw::https::begin()'),
      'the slots are taken before Wi-Fi and the HTTPS server cut the heap up')

hs = open(os.path.join(GW, 'core_https.cpp')).read()
check('const int sessions = kept > 0 ? kept : GW_HTTPD_MAX_SOCKETS;' in hs
      and 'conf.httpd.max_open_sockets = sessions;' in hs,
      'the HTTPS server takes as many sessions as have kept buffers')
check('conf.httpd.lru_purge_enable = true;' in hs and 'conf.httpd.backlog_conn = 8;' in hs,
      'one connection more closes the least recently used idle session; more wait in the backlog')
m = re.search(r'bool leanClose\(\) \{(.*?)\n\}', hs, re.S)
lc = m.group(1) if m else ''
check(lc.find('if (havePsram()) return false;') < lc.find('if (mem::tlsSessionsKept() > 0) return false;') < lc.find('GW_LEAN_KEEP_FREE'),
      'with kept buffers sessions stay alive (no handshake per answer)')

cfg = open(os.path.join(GW, 'gw_config.h')).read()
check(re.search(r'#define GW_FW_VERSION\s+"1\.12\.2"', cfg) is not None, 'gateway firmware 1.12.2')

print()
if fails:
    print('%d failed' % len(fails))
    sys.exit(1)
print('all good')
