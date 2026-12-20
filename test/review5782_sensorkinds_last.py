#!/usr/bin/env python3
"""(5.78.2) Settings > Devices: "The Sensors page" is the last card of the section, below the ESP32 gateways and
the TVs, so the long list of kinds does not push the gateways down.

    python3 test/review5782_sensorkinds_last.py < /dev/null
"""
import re
import sys
from pathlib import Path

src = (Path(__file__).resolve().parent.parent / 'web' / 'index.php').read_text()
tags = re.findall(r'<div class="card[^"]*" data-sec="dev-devices"[^>]*>', src)
ids = [(re.search(r'id="([\w-]+)"', t) or [None, ''])[1] for t in tags]
print('cards:', ids)
ok = ids and ids[-1] == 'sensorkinds-card' and ids.count('sensorkinds-card') == 1 \
    and ids.index('esp-card') < ids.index('sensorkinds-card') and ids.index('tv-card') < ids.index('sensorkinds-card')
print('ok   the Sensors page card is the last of Devices' if ok else 'FAIL the Sensors page card is not last')
sys.exit(0 if ok else 1)
