# TI CC2652P Zigbee router (50 or 64 children) with ZIGMon's console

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
- ZIGMon's changes: [router-cli.patch](router-cli.patch) and [router-cli-preinclude.patch](router-cli-preinclude.patch)
  (1.10.0, both builds): the router's console, below; [router-64children.patch](router-64children.patch) (the 64-children
  build only): in the `IS_ROUTER` block of `source/preinclude.h`, `NWK_MAX_DEVICE_LIST` is 64 instead of 50.

Two images come out of one run: `CC1352P2_CC2652P_launchpad_router_zigmon_<date>.hex` (Koenkk's 50 children) and
`CC1352P2_CC2652P_launchpad_router_64children_<date>.hex`, both with the console.

## The router's console (gateway firmware 1.10.0)

Koenkk's router says nothing over the UART; ZIGMon's builds answer a small console on the UART the ZNP uses on these boards
(`CONFIG_DISPLAY_UART`: DIO12 RX, DIO13 TX, 115200 8N1, no flow control), so the SLZB-06U's gateway shows the same router
cards as the SLZB-06Mg26U's EFR32 router: its network, children, neighbours, counters, the map, and Identify, Restart,
Leave and Join. It takes the EmberZNet router CLI's commands and prints their answers in the same formats
(`esp32/ZigmonGateway/efr_router.h` reads both), every answer ending with the prompt `> `:

| command | answer |
|---|---|
| `version` | `stack ver. [Z-Stack 3.x.0 20250403 + ZIGMon CLI]` |
| `zigmon trace on` / `zigmon trace off` | (pre-release) once a second, a `zt ...` line for each change of the association and neighbour tables (a child added, heard, sent to, a failed send, gone; the node's state); the gateway writes every `zt` line into its log as `router trace:`. Off at start, RAM only |
| (always) | `zt bdb mode M status S remaining R`: each commissioning step the stack reports (mode 0x02 network steering, 0x04 initialization, ...; status 0 success, 2 no network, 3 target failure ...), and `zt steering request status S` after `plugin network-steering start` (0: the stack took it) - why a router does not join |
| `zigmon bdb` | the last 8 commissioning notifications since start (the ones at boot too: `zt bdb #N mode M status S remaining R`) and the stack's commissioning attributes (`zt bdb attrs onnet O mode M status S primary P secondary Q default D`: on a network, the modes asked, the last status, the channel masks) |
| `zigmon mem` | `zt mem heap <total> <free> <largest> stack <size> <used> ram 80 flash 352`: TI-RTOS7's default heap (`Memory_getStats`) and the application task's stack (`Task_stat`); the gateway reads it with each refresh and the System page draws it |
| `zigmon dump` | every entry of the association and neighbour tables with all its fields (`zt ...` lines) |
| `info` | `node [(>)EUI64] chan [N] pwr [N]`, `panID [..] nodeID [..] xpan [0x(>)..]`, `parentID [..] parentRssi [-]` (Z-Stack keeps no RSSI of the parent), `stack ver.`, `nodeType [0x02]`, `network state [NN]` (0 none, 1 joining, 2 joined, 3 orphaned) |
| `plugin stack-diagnostics child-table` | `N: Sleepy|RxOn 0x<id> (>)<EUI64>` from the association table, `U of S entries used.` |
| `plugin stack-diagnostics neighbor-table` | `N: 0x<id> <lqi> <in> <out> <age> 0x<frame counter> (>)<EUI64>`: the parent and router neighbours (association table and neighbour table); `in` is the stack's cost of the received LQI (`nwkConvertLqiToCost`), `out` the link status's tx cost, `age` its age |
| `plugin counters simple-print` | `N) <name>: <value>`: the stack's diagnostic counters (`FEATURE_SYSTEM_STATS`, `ZDiagsGetStatsAttr`) under EmberZNet's names, each only once it has counted - a counter the stack does not keep is never printed as 0 |
| `plugin network-steering start 0` | network steering (join an open network) |
| `network leave` | the BDB's reset of local action: it leaves, forgets the network and looks for one to join |
| `write <ep> 0x0003 0x0000 1 0x21 {LLHH}` | Identify for that time on the app's endpoint (8) |
| `reset`, `help` | a restart; the commands |

Anything else answers `No command found`. The console reads the stack's tables and asks it through `zstackapi`; it changes
nothing but by the four actions above. The gateway finds the router by its `version` answer (`ti::FOUND_ROUTER_CLI`) and
hands its UART to the same client the EFR32 router uses (`core_efr32`); Koenkk's plain router (silent) keeps the card that
tells it by its image's fingerprint.

The bootloader stays as Koenkk has it (ROM bootloader, backdoor on DIO15 active low), so the image is
flashed and recovered the same way as Koenkk's.

## How

[build-router.sh](build-router.sh) does every step; [.github/workflows/ti-router.yml](../.github/workflows/ti-router.yml)
runs it on a GitHub runner (TI's download servers have to be reachable) and commits the images here as
`out/CC1352P2_CC2652P_launchpad_router_zigmon_<date>.hex` and `out/CC1352P2_CC2652P_launchpad_router_64children_<date>.hex`
with their `.sha256`. The workflow runs when
`cc26xx/` (outside `out/`) or the workflow changes on the working branch, or by hand.

## Licence

The firmware is Texas Instruments' Z-Stack (SimpleLink CC13xx/CC26xx SDK), under TI's BSD-style licence
(the SDK's `license_simplelink_cc13xx_cc26xx_sdk_8_30_01_01.txt`: redistribution in binary form is allowed
when the copyright notice and the licence come with it, and only for use on TI devices), with Koenkk's
patch (Z-Stack-firmware, MIT) and ZIGMon's changes (the console and the 64-children line).
