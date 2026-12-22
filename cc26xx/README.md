# TI CC2652P Zigbee router with 64 children

The SMLIGHT SLZB-06U (and the other CC2652P / CC1352P-2 boards) can run as a Zigbee router with
Koenkk's Z-Stack router firmware. Koenkk's router keeps up to 50 children; ZIGMon's build keeps 64.
Everything else is Koenkk's router 20250403, built the way his
[COMPILE.md](https://github.com/Koenkk/Z-Stack-firmware/blob/master/coordinator/Z-Stack_3.x.0/COMPILE.md) says.

## What is built

- TI SIMPLELINK-LOWPOWER-F2-SDK 8.30.01.01, Code Composer Studio 20.1.0 (TI Arm Clang and SysConfig
  as CCS installs them), project `zr_genericapp_CC1352P_2_LAUNCHXL_tirtos7_ticlang`, launchpad variant
  (`LAUNCHPAD_CONFIG 1`: RF switch on DIO28/DIO29, the same pinout as Koenkk's
  `CC1352P2_CC2652P_launchpad_router_*.hex`).
- Koenkk's `coordinator/Z-Stack_3.x.0/firmware.patch` from
  Koenkk/Z-Stack-firmware@4636f78b8827f7a8d924e814a7480c7aa1d1563d (sha256 checked), the parts for the SDK
  sources, the router project and the CC1352P-2 SysConfig outputs it shares with the coordinator.
- ZIGMon's one change, [router-64children.patch](router-64children.patch): in the `IS_ROUTER` block of
  `source/preinclude.h`, `NWK_MAX_DEVICE_LIST` is 64 instead of 50.

The bootloader stays as Koenkk has it (ROM bootloader, backdoor on DIO15 active low), so the image is
flashed and recovered the same way as Koenkk's.

## How

[build-router.sh](build-router.sh) does every step; [.github/workflows/ti-router.yml](../.github/workflows/ti-router.yml)
runs it on a GitHub runner (TI's download servers have to be reachable) and commits the image here as
`out/CC1352P2_CC2652P_launchpad_router_64children_<date>.hex` with its `.sha256`. The workflow runs when
`cc26xx/` (outside `out/`) or the workflow changes on the working branch, or by hand.

## Licence

The firmware is Texas Instruments' Z-Stack (SimpleLink CC13xx/CC26xx SDK), under TI's BSD-style licence
(the SDK's `license_simplelink_cc13xx_cc26xx_sdk_8_30_01_01.txt`: redistribution in binary form is allowed
when the copyright notice and the licence come with it, and only for use on TI devices), with Koenkk's
patch (Z-Stack-firmware, MIT) and ZIGMon's one-line change.
