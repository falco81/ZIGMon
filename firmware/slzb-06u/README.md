# SLZB-06U: Zigbee router firmware 20250403 for SLZB OS

`CC1352P2_CC2652P_launchpad_router_20250403_slzb.bin` is the Z-Stack **router** firmware 20250403 for the
CC2652P (Koenkk/Z-Stack-firmware, `CC1352P2_CC2652P_launchpad_router_20250403.hex`), unchanged, packed into
SMLIGHT's "SLZBv1" format so that SLZB OS takes it for the radio of an SLZB-06U in *Zigbee Router* mode.

SMLIGHT's own catalogue offers the SLZB-06U no router newer than 20221102. That one joins a Zigbee 3.0
coordinator (Ember, Z2M `adapter: ember`) once, but after it has been removed it cannot join again: the
coordinator's trust-centre link-key check times out (`TC_REQUESTER_VERIFY_KEY_TIMEOUT` in Zigbee2MQTT's log)
and every request to it fails with "Delivery failed". With 20250403 the check passes
(`TC_REQUESTER_VERIFY_KEY_SUCCESS`) and the interview completes - tried on a real SLZB-06U against an Ember
coordinator.

## Flashing it

1. SLZB OS: set *Mode* to Zigbee Router, then update the Zigbee radio's firmware from this file (the Zigbee
   firmware update, not *Flash the custom firmware*, which is for the ESP32).
2. Restart the SLZB, open joining in Zigbee2MQTT (*Permit join*) and watch it join; close joining again.

If SLZB OS refuses the file, the radio keeps the firmware it has. The CCFG block (the bootloader's settings)
is the same as in SMLIGHT's own router images, so the radio can always be flashed again.

## Checking it, or packing another one

    python3 tools/slzb-fw.py info firmware/slzb-06u/CC1352P2_CC2652P_launchpad_router_20250403_slzb.bin
    python3 tools/slzb-fw.py pack <image>.hex <image>_slzb.bin

sha256 `45a002668fba1a05eb5fb82a19e0c18703a5145e13b4fde348b2ef0fd4469628`

The firmware is Koenkk's build of Texas Instruments' Z-Stack; its source and licence:
https://github.com/Koenkk/Z-Stack-firmware
