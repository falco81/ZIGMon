"""(5.90.2 / gateway 1.12.1) The ESP32-WROOM-32 DevKit's LED is GPIO 1, which is also UART0 TX - the serial
console the USB set-up talks to. At boot the led module darkened that LED before it knew the pin was the
console's, so GPIO 1 became a plain output and nothing after the bootloader reached the USB port: the set-up
over USB never saw the prompt. The early write must know the console pin first, and the sketch puts UART0
back on its own pins right after Serial.begin()."""
import os, re, sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
GW = os.path.join(ROOT, 'esp32', 'ZigmonGateway')
fails = []


def check(cond, what):
    print(('ok    ' if cond else 'FAIL  ') + what)
    if not cond:
        fails.append(what)


led = open(os.path.join(GW, 'mod_led.cpp')).read()
m = re.search(r'void earlyPin\(int pin, int pin2, bool low2\) \{(.*?)\n  \}', led, re.S)
check(m is not None, 'the led module has earlyPin()')
body = m.group(1) if m else ''
i_share = body.find('shareConsole(')
i_write2 = body.find('out2_.write(')
check(i_share >= 0 and 'userLedOnConsole' in body, 'earlyPin() marks the console pin when the board LED is on UART0 TX')
check(0 <= i_share < i_write2, 'earlyPin() marks the console pin before its first write to the second LED')

ino = open(os.path.join(GW, 'ZigmonGateway.ino')).read()
m = re.search(r'Serial\.begin\(115200\);\s*#if GW_IS_WROOM32\s*(?://[^\n]*\n\s*)*Serial\.setPins\(3, 1\);\s*#endif', ino)
check(m is not None, 'on the WROOM-32 UART0 goes back to RX 3 / TX 1 right after Serial.begin()')
i_begin = ino.find('Serial.begin(115200);')
i_banner = ino.find('Serial.printf("ZIGMon Gateway')
check(m is not None and m.end() < i_banner, '... before the first line the console prints')

wr = open(os.path.join(GW, 'led_write.h')).read()
check('if (pin >= 0 && pin == console_)' in wr and 'Serial.setPins(-1, (int8_t)pin)' in wr,
      'the shared pin is still taken only while lit and handed back to UART0')

# (1.12.1) no PSRAM: a TLS session (~36 KB) leaves no room for another - a kept-alive one is let go after its answer
# when internal RAM is short, so ZIGMon, the gateway's own page and Detect each find room in turn
hs = open(os.path.join(GW, 'core_https.cpp')).read()
m = re.search(r'esp_err_t send\(httpd_req_t\* req, Response& r\) \{(.*?)\n\}', hs, re.S)
body = m.group(1) if m else ''
check('const bool lean = leanClose();' in body and 'lean ? "close" : "keep-alive"' in body
      and 'httpd_sess_trigger_close(req->handle, httpd_req_to_sockfd(req))' in body,
      'an answer says Connection: close and closes its session when leanClose()')
check(body.count('"Connection"') == 1, 'one Connection header, never both')
m = re.search(r'bool leanClose\(\) \{(.*?)\n\}', hs, re.S)
lc = m.group(1) if m else ''
check('if (havePsram()) return false;' in lc and 'GW_LEAN_KEEP_FREE' in lc and 'GW_LEAN_KEEP_BLOCK' in lc,
      'leanClose(): only without PSRAM, by free internal RAM and its largest block')
cfg = open(os.path.join(GW, 'gw_config.h')).read()
fr = re.search(r'#define GW_LEAN_KEEP_FREE\s+(\d+)', cfg)
bl = re.search(r'#define GW_LEAN_KEEP_BLOCK\s+(\d+)', cfg)
check(fr and bl and int(bl.group(1)) > 16717 and int(fr.group(1)) >= 2 * 16717,
      'the thresholds leave room for a handshake (two 16 717-byte record buffers)')
check(re.search(r'#elif GW_IS_WROOM32\s*\n//[^\n]*\n#  define GW_HTTPD_STACK\s+9216', cfg) is not None
      and re.search(r'#if GW_IS_WROOM32\s*\n#define GW_LOOP_STACK\s+7168', cfg) is not None,
      'the WROOM-32 gives back the stack it never used (httpd 9 KB, the loop 7 KB)')
check(cfg.index('#  define GW_IS_WROOM32 1') < cfg.index('GW_HTTPD_STACK'), 'GW_IS_WROOM32 is known before the stacks')

print('%d failed' % len(fails) if fails else 'all good')
sys.exit(1 if fails else 0)
