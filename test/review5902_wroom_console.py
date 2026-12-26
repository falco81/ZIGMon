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

print('%d failed' % len(fails) if fails else 'all good')
sys.exit(1 if fails else 0)
