"""(5.91) nginx's audio-only plain-HTTP server (port 8008) was there for the ESP32-WROOM-32, which had no room for
TLS beside Bluetooth. The board is no longer supported, so the server, the setting that named its port, the firewall
item that let it in and the daemon's plain road are gone: every gateway fetches its sound over https."""
import pathlib, sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
fails = []


def check(cond, what):
    print(('ok    ' if cond else 'FAIL  ') + what)
    if not cond:
        fails.append(what)


conf = (ROOT / 'deploy' / 'nginx-zigmon.conf').read_text()
check('8008' not in conf and 'zigmon-audio' not in conf, 'the shipped nginx file has no plain-HTTP audio server')
inst = (ROOT / 'install.sh').read_text()
check("text.find('listen      8008;')" not in inst, 'the installer no longer fills in its subnets')
check('5.91.0|nginx-zigmon.conf|removed: the plain-HTTP server on port 8008' in inst,
      'the upgrade tells you to take it out of your own nginx file')
src = (ROOT / 'zigmon.py').read_text()
check('audio_http_port' not in src and '_aud_plain' not in src and "'audiohttp'" not in src and '/zigmon-audio' not in src,
      'the daemon: no plain road, no port setting, no firewall item')
page = (ROOT / 'web' / 'index.php').read_text()
check('audio_http_port' not in page and 'url_http' not in page and 'url_http' not in src, 'the page: no plain-HTTP port setting')
check("'esp32/esp32-wroom32'" not in page and 'FL_FLASH_NEED' not in page and "'esp32-wroom32'" not in page
      and 'beside the updater' not in page, 'the USB flasher: no ESP32-WROOM-32 build, no one-slot update beside an updater')
check("'esp32-wroom32'" not in src and '_esp_lean' not in src and '_esp_fw_updater_begin' not in src,
      'the daemon: no WROOM-32 name, no lean polling, no update through an updater')

print()
if fails:
    print('%d failed' % len(fails))
    sys.exit(1)
print('all good')
