# ZIGMon radio - firmware for the EFR32MG26 of the SMLIGHT SLZB-06Mg26U

A small RAIL application (no Zigbee, no BLE stack) that makes the stick's EFR32MG26 a second radio
for the ZIGMon gateway firmware on its ESP32: a BLE advertising receiver and transmitter, a raw GFSK
radio (Mi-Light / PL1167, XN297-style, nRF24-style remotes), and a 2.4 GHz energy scan. The serial
protocol to the ESP32 is `esp32/PROTOCOL.md` section 14; the gateway side is the `efr32radio` module
(`esp32/README.md` section 17). It is installed over the chip's own Gecko bootloader; the bootloader
is never written.

## Build

```
tools/build-efr32.sh               # fetch, test, build, write efr32/dist/ and esp32/ZigmonGateway/efr32_fw.h
tools/build-efr32.sh --regen-phy   # also run the radio configurator on radio/zigmon.radioconf
tools/build-efr32.sh --check       # efr32/dist and efr32_fw.h match a fresh build?
make -C efr32 test                 # the native tests only (host gcc)
```

Pinned, cached outside the repository (`~/.cache/zigmon-efr32`):

| What | Version | Checked by |
|---|---|---|
| Simplicity SDK | v2025.6.2, `simplicity-sdk.zip` from the GitHub release | SHA-256 `463021f42ab1b4eeb1ca69660d3e8fccda4db76bd95b9cccec2c2bcba87550de` |
| Arm GNU toolchain | Ubuntu 24.04 `gcc-arm-none-eabi` 15:13.2.rel1-2 (GCC 13.2.1), binutils 2.42, newlib 4.4.0 | apt (signed index), SHA-256s in the script |
| Radio configurator (only `--regen-phy`) | the SDK's `platform/radio/efr32_multiphy_configurator` (2502.6.4) on Python 3.11 with numpy 2.4.6, scipy 1.17.1, lxml 6.2.0, jinja2 3.1.6, pyyaml 6.0.4 | pinned in the script |

silabs.com is not needed: no SLC, no Simplicity Studio, no Simplicity Commander. The Makefile
compiles the SDK sources this firmware needs (the EFR32MG26 device files and startup, emlib, the
PA conversion tables, the built-in BLE PHYs for a 39 MHz crystal) and links the prebuilt
`librail_efr32xg26_gcc_release.a`. Our own sources build with `-Wall -Wextra -Wpedantic -Wshadow
-Wstrict-prototypes -Wmissing-prototypes -Werror`; the SDK's quietly. `tools/gbl.py` writes the
`.gbl` (GBL v3: HEADER, APPLICATION, PROG, END with its CRC-32; unsigned, unencrypted) and reads one
back; `tools/embed.py` turns it into the C header the gateway firmware embeds. The build is
reproducible (the same bytes from the same sources).

Output: `dist/zigmon-radio-<version>.gbl` (1.0.2: 85 244 bytes; the application 85 144 bytes from
0x08006000) and `dist/SHA256SUMS`. `tools/build-firmware.sh` runs `tools/build-efr32.sh --check` first (and the
build when that differs), embeds the image into the gateway firmware (the fallback that is always at hand),
copies it into `esp32/dist/` and lists it in `firmware.json` under `radio_builds`; `tools/make-release.sh`
refuses a radio build older than `efr32/` (`tools/esp32_fw_dist.py check`).

### The version, and when to bump it

ZIGMon radio has its own version, `ZR_VER_MAJOR/MINOR/PATCH` in `src/zr_app.h` (written into the GBL's
application tag as `major << 16 | minor << 8 | patch`, which the gateway and ZIGMon read). Bump it with every
change that goes out in a release, so a gateway and ZIGMon can tell the images apart and offer the newer one:

- **patch** (1.0.0 → 1.0.1): fixes and diagnostics, the protocol unchanged or extended additively (a request
  or an INFO field an older gateway ignores);
- **minor**: new capabilities (a new `ZR_CAP_*`, new requests the gateway uses when it sees them);
- **major**: a change an older gateway firmware cannot talk to (`ZR_PROTO_VERSION` changes with it).

Keep the version low (a bootloader with rollback protection refuses an application older than the newest it
has run, so a low version never locks out SMLIGHT's own firmware or a downgrade). The ESP32 firmware's version
(`GW_FW_VERSION`) is bumped separately; a new radio image changes the gateway's sources (`efr32_fw.h`), so both
images in `esp32/dist/` are rebuilt with it.

### 1.1.4 (the Zigbee monitor's active survey)

- `ZR_ZB_BEACON` (0x3A, capability `ZR_CAP_BEACON_REQ` 0x8000): one standard IEEE 802.15.4 beacon request on a channel
  (FCF 0x0803, PAN and address 0xFFFF, command 0x07; the FCS is the radio's), at most one per 250 ms; the receiver goes
  to that channel right after it, a whole 802.15.4 slice, so the beacons that answer within milliseconds are heard.
  Gateway 1.6.1 sends it on each other channel of the survey when *Ask on each channel* is on.

### 1.1.3 (802.15.4 mode starts: the Zigbee monitor and the range test work)

Found with 1.1.2 on the SLZB-06Mg26U: switching the Zigbee monitor on logged `RAIL_IEEE802154_Init failed with invalid
parameter (0x21)`. With auto-ack off, RAIL applies the config's four state transitions as given, and they were left at 0
(`RAIL_RF_STATE_INACTIVE`), which RAIL refuses. They are now RX after a receive and IDLE after a send (the same as the other
modes), with the documented ack timeout. The test RAIL now refuses an invalid transition the way the chip does, so the old
code fails its 802.15.4 tests.

### 1.1.2 (ZB_RX and RANGE renumbered: the radio stops being reset)

The cause of 1.1.0's silence, found with 1.1.1's log on the SLZB-06Mg26U: no fault and no watchdog (the reset cause was
always the gateway's pin) - ZB_RX was request **0x40**, so its answer was **0xC0**, BOOT's type. The gateway read the answer
as an event, waited for an answer that never came, and after 3 tries reset the radio; RANGE (0x41, answered as 0xC1 = ADV)
had the same flaw. Now:

- **ZB_RX is 0x38 and RANGE 0x39**, under capability bits of their own (0x2000, 0x4000). 0x0100 and 0x1000 are retired, so a
  gateway of 1.5.0 or 1.5.1 never sends the old types to 1.1.2 (it sees neither capability).
- A request at 0x40 or above is not answered at all (`ZR_IS_REQUEST`), so no answer can be read as an event.
- Tests: every request's answer is checked to be apart from the events, on both sides.

### 1.1.1 (what ended the last run: a fault or the watchdog)

1.1.0 answered PING and INFO on the SLZB-06Mg26U and then stopped answering within about a second, again and again; no
test here shows why. 1.1.1 changes no radio behaviour and adds the means to find out:

- **Fault handlers** (hard, memory, bus, usage, secure): the stacked PC and LR, CFSR, HFSR and the fault address go into
  the backup RAM (`BURAM->RET[24..31]`), then a system reset.
- **A watchdog** (WDOG0 on the LFRCO): 1 s, fed by the main loop and by the loops that run long on purpose (GFSK repeats,
  the self-test's receive); its warning at 0.75 s - before the gateway resets a radio that leaves 3 requests unanswered
  (about 1.1 s) - writes where the code was stuck (the interrupted PC), at the highest interrupt priority.
- **Crumbs**: what the main loop is doing (a request being handled, its steps), written to the backup RAM as it goes.
- The record goes out in BOOT and INFO's third extension (esp32/PROTOCOL.md 14.10); the gateway logs it once per crash.
- **Fixed**: an energy sweep of the whole band with busy % (84 bins) did not fit a frame and was dropped whole - the
  spectrum and the Interference guard got nothing from 1.1.0. Its busy % now follows in an event of its own (EV_BUSY).

### 1.1.0 (the Zigbee band, extended BLE advertising, busy %, the range test)

New capabilities (esp32/PROTOCOL.md 14.10), each with its `ZR_CAP_*`; an older gateway sees none of them and asks for none:

- **802.15.4 receive** (`ZR_ZB_RX`, `ZR_EV_ZB`): RAIL's IEEE 802.15.4 2.4 GHz PHY, promiscuous, no auto-ack, never sends on a
  Zigbee network; a third participant in the receive schedule beside BLE and GFSK. Frames whose FCS failed only when asked.
- **Extended advertising** (`ZR_EV_ADV_EXT`): an ADV_EXT_IND's AuxPtr is followed from the RAIL callback with
  `RAIL_ScheduleRx` at the absolute time it gives, on the 1M, 2M or coded secondary PHY, chains up to 4 hops put together
  (`src/zr_ext.c`); the coded PHY (long range, S=8) on the primary channels every other dwell when asked.
- **Busy %** (`ZR_CAP_OCCUPANCY`): an energy sweep counts the samples at or above a threshold per bin.
- **The range test** (`ZR_RANGE`, `ZR_EV_RANGE`): probes on an 802.15.4 channel with our own PAN 0x5A47 and magic "ZMRT",
  answered at once by the other gateway with what it heard (RSSI, LQI, its power).
- INFO's second extension (counters of the above, the BLE PHY in use); steps 16-19.

Tested natively (`tests/test_zr.c`, `tests/test_radio.c` with the RAIL stub's 802.15.4, coded / 2M and scheduled receive)
and against the gateway's code (`esp32/tests/test_efr32.cpp`); **not on the board** - the AuxPtr timing and the coded PHY
above all.

### 1.0.2 (fixes from the second run on the board)

- **BLE received nothing, and the spectrum stopped at 2440 MHz**: one cause. 1.0.1 asked for the legacy non-Viterbi BLE
  PHY (`RAIL_BLE_ConfigPhy1Mbps`), which Series 2 does not have (the xG26's RAIL library has no `RAIL_BLE_Phy1Mbps`;
  it refuses). By then `RAIL_BLE_Init` had already replaced our PHY with BLE's own (channels 0..39 at 2402 + 2n MHz),
  but 1.0.1 still took our PHY for loaded: the energy scan ran on BLE's channel configuration - bins 0..39 measured at
  the wrong frequencies, 40..83 refused by `RAIL_StartRx` with `RAIL_STATUS_INVALID_PARAMETER` (0x21, the "33" shown;
  a `RAIL_Status_t` is an `sl_status_t`) - and the self-test's 2440 MHz (channel 40) was refused too. Now BLE uses
  `RAIL_BLE_ConfigPhy1MbpsViterbi` (as the SDK's `rail_util_protocol`) and `RAIL_SetStateTiming` without BLE's RX search
  timeout; a step that fails de-initialises BLE again and leaves "nothing loaded", so the next user loads its PHY from
  the start; our PHY counts as loaded only when channels 0 and 83 are both valid. A PHY is loaded at start-up.
- The radio code is `src/zr_radio.c` (portable over RAIL's API), tested natively against a RAIL stub that records every
  call and enforces the documented order (`tests/test_radio.c`, `tests/rail_stub.*`, `tests/stub/`).
- The steps are numbered for all of INFO (`ZR_STEP_*`, PROTOCOL.md 14.3), `rail_init` clears once a later switch works,
  a status above a byte reads 0xFE (not a wrong small number), SELFTEST adds the step that kept RX / TX from starting.
- An energy sweep runs in parts of ~20 ms with the UART served in between; the receive schedule waits for its end.

### 1.0.1 (fixes from the first run on the board)

- RAIL's `RAIL_ConfigChannels` answers the first channel of the configuration; ours starts at channel 0, which
  1.0.0 took for a failure: no GFSK PHY loaded (the energy scan read nothing: every Zigbee channel at the floor),
  and the BLE PHY, de-initialised on the way, was not set up again. Now a channel RAIL does not take is the failure.
- The PA's power curves are initialised (`sl_rail_util_pa_init`, as an SDK project does) and the PA is configured
  after every PHY change, so the TX power converts; until a power is taken, INFO says "not set" (0x7FFF) instead of
  RAIL's minimum (shown as -3276.8 dBm).
- The 2.4 GHz RF path is set explicitly (`RAIL_ConfigAntenna`, path 0 as an SDK project's default; the module's
  setting `rf_path` picks 1); calibrations pending after a PHY change run at once; the energy scan waits for a valid
  RSSI before its dwell; HFXO precision is set as `sl_device_init_hfxo` does.
- Time comes from the cycle counter (no interrupt needed); interrupts the bootloader may have left masked are opened.
- INFO grows an extension (PROTOCOL.md 14.3): the RAIL set-up's result per step, the last RAIL error, the RF path,
  the radio state, HFXO, and where packets go (RX starts, packets, CRC failures, queue losses, filtered, repeats,
  not adverts, forwarded, RSSI samples, radio events); and a `SELFTEST` request (1 s RX on 2440 MHz, RSSI min/max,
  one advertisement and its TX done).

## Layout

| File | |
|---|---|
| `src/zr_proto.h` | the protocol's numbers (the gateway's `efr_link.h` mirrors them; a test checks) |
| `src/zr_frame.*` | COBS, CRC-16/CCITT-FALSE, the frame decoder (portable C) |
| `src/zr_app.*` | requests, events, the receive schedule (BLE and GFSK share the radio in slices), the BLE filters and duplicate filter, the advertising slots, the energy sweep (portable C over `zr_hal.h`) |
| `src/zr_pins.*` | pin discovery: edge counts to UART lines (portable C) |
| `src/zr_radio.*` | (1.0.2) the radio on RAIL: BLE mode for adverts, our PHYs for GFSK and RSSI, the PHY switches in the documented order, the PA and RF path, the self-test (portable over RAIL's API) |
| `src/hal_efr32.c` | the chip: clocks (HFXO, CTUNE from the MFG_CTUNE token or 140), pin discovery, USART0 with interrupt rings, the cycle counter, temperature, `main()` |
| `src/app_props.c` | the Gecko bootloader's application properties (version 0x00010000, type flex, unsigned) |
| `src/sdk_glue.c` | the two GPIO calls RAIL's PTI code links against, newlib stubs |
| `radio/zigmon.radioconf` | the GFSK PHYs, as the radio configurator takes them; `rail_config.c/.h` its output (committed) |
| `efr32mg26_app.ld` | the linker script: flash from 0x08006000 (behind the 24 KB bootloader), RAM from 0x20000004 |
| `tests/` | `test_zr.c` + `host_hal.c` (the same C files on x86), `test_radio.c` + `rail_stub.*` + `stub/` (zr_radio.c against a RAIL that enforces the documented call order), `test_gbl.py` |

## The PHYs (radio/zigmon.radioconf)

Made by the SDK's own radio configurator (the Python one Simplicity Studio runs) for the xG26
("caracal"), from its *Base* profile's 2.4 GHz 2GFSK PHYs with these overrides: base 2400 MHz, 1 MHz
spacing, channels 0-83, an 8-bit preamble, a 32-bit sync word, MSB first, no CRC, no whitening, fixed
length 32 (the sync word and the length are set at run time with `RAIL_ConfigSyncWords` and
`RAIL_SetFixedLength`):

| PHY | Rate | Deviation (actual) | h | Bandwidth | For |
|---|---|---|---|---|---|
| 0 | 1 Mbps | 253.6 kHz | 0.51 | 1.5 MHz | PL1167 / Mi-Light, BLE-like; the energy scan |
| 1 | 1 Mbps | 201.4 kHz | 0.40 | 1.4 MHz | nRF24 / XN297 at 1 Mbps (their 160 kHz is below the demodulator's h 0.4) |
| 2 | 2 Mbps | 403.9 kHz | 0.40 | 2.5 MHz | nRF24 at 2 Mbps |
| 3 | 250 kbps | 159.8 kHz | 1.28 | 570 kHz | nRF24 at 250 kbps |

BLE uses the RAIL library's own BLE 1M PHY in BLE mode (`RAIL_BLE_ConfigPhy1MbpsViterbi`, the only 1 Mbps BLE PHY
of Series 2; channels 37/38/39 = physical 0/12/39, access address 0x8E89BED6, CRC init 0x555555, whitening from the
logical channel, no RX search timeout).

## What is not verified (no hardware here)

- **The part**: built for `EFR32MG26B420F3200IM48` (+20 dBm PA, 3200 KB flash, 512 KB RAM), as the SLZB-06Mg26
  is generally described; the B410/B5xx variants share the die. Its `INFO` answer carries `DEVINFO->PART`.
- **The UART pins** of the EFR32 on this board are not published: they are found at run time (PROTOCOL.md 14.2).
  If the ESP32 cannot drive the discovery patterns (a line it must not drive is driven), ZIGMon radio does not start its UART.
- **Unsigned images**: the SDK's default bootloader configuration takes unsigned GBLs and boots unsigned applications
  (`BOOTLOADER_ENFORCE_SIGNED_UPGRADE 0`, `BOOTLOADER_ENFORCE_SECURE_BOOT 0` for Series 2); community builds (darkxst,
  NabuCasa) are unsigned and install on SMLIGHT sticks. If SMLIGHT's bootloader enforces signatures, the upload is
  aborted with an error and nothing is written. If it has rollback protection, our low version (1.0.0) is refused
  rather than ever blocking a later Zigbee image.
- **The crystal**: 39 MHz assumed (the xG26 reference design; the PHYs and the built-in BLE PHYs are for it). CTUNE:
  the user data page's MFG_CTUNE token when SMLIGHT wrote one, else 140.
- **The GFSK PHYs** against real remotes: the PL1167's and XN297's exact deviations, a 1-byte preamble's acquisition
  (the configurator warned of nothing, but short preambles cost sensitivity), the sync word's bit order (RAIL documents
  `syncWord1` as sent least significant bit first; ours is reversed for it).
- **The energy scan**: RSSI as RAIL reports it on the 1 Mbps PHY (about 1.4 MHz wide), not calibrated; the Zigbee
  channels' noise takes the loudest of the three 1 MHz bins around each centre.
- **The PA**: the 2.4 GHz HP PA at 3.3 V (`RAIL_TX_POWER_MODE_2P4GIG_HP`); the board's RF path, unknown.
- Everything above runs only in simulation: the protocol logic natively (`tests/test_zr.c`), against the gateway's
  code (`esp32/tests/test_efr32.cpp`) and the Python simulator (`test/mockefr32.py`).

## Radio modes: the third-party images (esp32/PROTOCOL.md 14.8)

Besides ZIGMon radio the gateway can run the EFR32 as a Zigbee coordinator (EmberZNet NCP, bridged to TCP 6638), a Zigbee
router (EmberZNet SoC) or a Thread RCP (OpenThread, bridged to TCP 6639). Those images are **not built here**; the release
**ships** the community builds (below) in `esp32/dist/`:

- **Why not built from the cached Simplicity SDK.** The SDK v2025.6.2 holds what they need - EmberZNet's prebuilt
  `cortex-m33` stack libraries (`protocol/zigbee/build/gcc/cortex-m33/...`), the NCP framework sources, OpenThread
  (`util/third_party/openthread`) and its EFR32 platform. But an NCP, router or RCP project is assembled by SLC: each
  `.slcp` names 6-28 components that pull in well over a hundred more (NVM3, the token manager, PSA crypto / SE manager,
  iostream or UARTDRV with flow control, power and clock manager, sleeptimer, legacy HAL, the event system), each with its
  configuration header, and SLC *generates* parts of the application (`sl_event_handler.c`, `sl_component_catalog.h`,
  the Zigbee stack callback dispatcher and ZAP-generated tables). ZIGMon radio needs none of that (RAIL, emlib, a few
  device files), which is why its Makefile works without SLC; doing the same for EmberZNet or OpenThread would mean
  re-implementing SLC's component resolution and code generation - without hardware to check the result, and for a
  coordinator that holds the user's Zigbee network. Not done; the community's and SMLIGHT's tested builds are used instead.
- **Where they come from.** darkxst/silabs-firmware-builder (a fork of NabuCasa's) has SLZB-06Mg26 manifests
  (`manifests/smlight/slzb06Mg26_zigbee_ncp.yaml` - 115200, software flow control, USART0 PA05/PA06, HFXO CTUNE 140;
  `..._zigbee_router.yaml` - 115200, no flow control, LED PC0; `..._openthread_rcp.yaml` - 460800, no flow control). The
  images shipped were built with the builder's own GitHub Actions (branch SiSDK, Simplicity SDK 2024.6.3) and checked with
  `tools/gbl.py` (unsigned GBL 0x03000000: APPLICATION, ERASEPROG, METADATA, END; written from 0x08006000; no bootloader
  or Secure Engine tag):

  | Mode (kind) | File in `esp32/dist/` | Size | SHA-256 |
  |---|---|---|---|
  | `zigbee_ncp` | `slzb06Mg26_zigbee_ncp_8.0.3.0_sw_flow_115200.gbl` (EmberZNet 8.0.3, 115200, XON/XOFF) | 270224 | `fa2b2d84…00ccfa6e` |
  | `zigbee_router` | `slzb06Mg26_zigbee_router_8.0.3.0_115200.gbl` (EmberZNet 8.0.3, 115200) | 311692 | `323565e2…14138cce` |
  | `thread_rcp` (`openthread_rcp`) | `slzb06Mg26_openthread_rcp_2.5.3.0_GitHub-1fceb225b_gsdk_2024.6.3_460800.gbl` (460800) | 120692 | `b97c132f…35e715f7` |

  GitHub Actions artifacts expire and need a login, so they are shipped with the release rather than linked.
  `third_party_images.json` is the one list of them (mode, kind, version, size, SHA-256, source, licence); the build
  (`tools/build-firmware.sh`) copies it into the signed `firmware.json` as `radio_third_party` without rebuilding them, and
  its `--check` refuses an image in `esp32/dist/` that is not exactly its entry (size, SHA-256, the gateway's GBL checks,
  the GBL application type of its kind). Replace one with `tools/pin-radio-image.py <mode> <file.gbl> --version <x>` (it
  checks the file as the gateway does, copies it into `esp32/dist/` and updates the list); `--check` checks them all. The
  gateway fetches them beside `firmware.json` (its GitHub source); ZIGMon's *Get latest from GitHub* keeps them in its
  repository and can send them to an SLZB gateway itself. Newer builds and ZIGMon's own variants come by the weekly
  workflow's pull request (below, "New radio images"). SMLIGHT publishes its own coordinator images (smlight.tech):
  upload one on the EFR32 radio page. **Not tested by ZIGMon on the board**; the Gecko bootloader is never written, so
  ZIGMon radio or SMLIGHT's firmware can always go back.
- **Licences** (`esp32/dist/efr32-third-party-NOTICE.txt`, shipped beside them). The EmberZNet and OpenThread images
  contain Silicon Labs' stack libraries, Simplicity SDK platform code and RAIL under the Silicon Labs Master Software
  License Agreement (MSLA), which permits redistributing them in binary form for use on Silicon Labs devices (they run
  only on the EFR32MG26); OpenThread itself is BSD-3-Clause; the community builder's scripts are Apache-2.0 (not in the
  files: they only built them). ZIGMon's own licence does not cover them.
- **Checks.** A shipped image must be exactly its size and SHA-256 (in the Ed25519-signed manifest), pass the gateway's
  GBL checks (no bootloader or Secure Engine upgrade, nothing below 0x08006000, the END CRC) and carry its mode's
  application type (Zigbee for the NCP and the router, Thread for the RCP) when it names one. After the install the NCP
  must answer ASH, the RCP Spinel, or ZIGMon radio goes back.

## New radio images

The workflow `.github/workflows/radio-images.yml` looks for newer community builds of the three third-party images for
the SLZB-06Mg26, builds ZIGMon's own variants of them, and opens a pull request that adds the new `.gbl` files to
`esp32/dist/` with their pins in `third_party_images.json`. It runs:

- **once a week** (Mondays, 03:37 UTC) on the default branch;
- **by hand**: Actions -> "EFR32MG26 radio images" -> Run workflow (with "force build" to build everything again) -
  GitHub offers this only once the workflow file is on the default branch;
- **on a push** to `claude/adoring-bell-mrcunj` that changes `efr32/manifests/**` or the workflow file - the way to
  start a build before the file reaches the default branch.

The pull request targets the branch the run was started from. What a run does:

1. **A release first** (the standard images only). The releases of darkxst/silabs-firmware-builder are read (GitHub
   API); per mode the newest release asset named `slzb06Mg26_zigbee_ncp_<ezsp>_sw_flow_115200.gbl`,
   `slzb06Mg26_zigbee_router_<ezsp>_115200.gbl` or `slzb06Mg26_openthread_rcp_<ot>_GitHub-<commit>_gsdk_<sdk>_460800.gbl`
   is downloaded (its size and the release's digest checked).
2. **Otherwise a build**, from the builder's branch `SiSDK`, in its own published container
   `ghcr.io/darkxst/silabs-firmware-builder:<tag>` (the tag computed as its CI does: the first 16 characters of
   `hashFiles('Dockerfile')`), with its `tools/build_project.py` and the same arguments; `efr32/manifests/*.yaml` are
   copied into its `manifests/smlight/` first. A standard mode no release makes newer is built when its manifest names
   another Simplicity SDK than the shipped image was built with (or one not known; a builder commit built once is not
   built again, an Actions cache marker). A **variant** (ours, below) is built when no build of it is shipped, or its
   manifest or SDK is not the one its shipped build was made from.
3. **Only newer.** The EmberZNet version in the NCP's and the router's file name, the OpenThread version then the SDK
   in the RCP's, against what `third_party_images.json` and `esp32/dist/firmware.json` ship. The same version again -
   another build, another OpenThread commit - is skipped, as is anything older. A variant is also taken when its
   manifest changed (its pin records `manifest_sha256` and `sdk`).
4. **Checked** as the gateway checks it: `tools/gbl.py`'s parse (tags, END CRC), nothing below 0x08006000, no
   bootloader or Secure Engine upgrade, 16 KB to 1 MB, its application type the mode's, the builder's metadata
   (fw_type, version, SDK, baud rate) agreeing with the file name; its SHA-256 recorded.
5. **Written** by `tools/radio-images-update.py` (the workflow runs only it; `update --incoming <dir> --dry-run` runs
   it by hand): the `.gbl` into `esp32/dist/` (the one it replaces removed), its pin - by its raw GitHub URL there,
   the gateway's default update folder - into `images` (a standard mode, replacing that mode's pin) or `variants`.
   `esp32/dist/firmware.json` and `firmware.json.sig` are never touched (the workflow refuses to commit them).
   `tools/esp32_fw_dist.py check` takes a third-party `.gbl` in `esp32/dist` exactly when a pin names it with its size
   and SHA-256, and refuses one no pin names.
6. **A pull request** "EFR32MG26 radio images: <versions>" on the branch `radio-images/<versions>`, with the versions,
   sizes, SHA-256, the source (release or build run) and the hardware warning. None is opened when a pull request for
   that branch exists already, open, merged or closed (a closed one means: not these versions).

**Variants** are ZIGMon's own manifests in `efr32/manifests/`, named `slzb06Mg26_<zigbee_ncp|zigbee_router|
openthread_rcp>_<variant>.yaml` (the builder names the image after the manifest:
`slzb06Mg26_zigbee_router_64children_<ezsp>_115200.gbl`). The first, `slzb06Mg26_zigbee_router_64children.yaml`, is
darkxst's router manifest with `SL_ZIGBEE_MAX_END_DEVICE_CHILDREN` 64 (the SDK's default for a router is 6 end-device
children; 64 is the stack's limit), the neighbor table 26, the address table 32, the broadcast table 64 and an APS
unicast queue of 32 - all of them `#define`s of `config/sl_zigbee_pro_stack_config.h` (component `zigbee_pro_stack`),
which the builder patches and aborts on when a name is not there. Variants are pinned under `variants`, and
`tools/build-firmware.sh` copies them into firmware.json's `radio_third_party` with `"variant"` and `"variant_label"`
("64 children"; `tools/esp32_fw_dist.py` `VARIANT_LABELS`) - one pin per mode and variant (esp32/PROTOCOL.md 14.8). The
EFR32 radio page offers the build next to the standard one (Switch… / Install again…: "Standard (6 end-device
children)" or "64 children (ZIGMon build)"), signed and SHA-256 checked as every pin; ZIGMon's repository keeps and sends
it too. An upload of `esp32/dist/<file>` still works.

**Nothing is signed by the workflow** - the release key never lives on GitHub. So: **read the pull request, merge it,
then make a release**: `tools/build-firmware.sh` copies the pins into firmware.json's `radio_third_party`, and
`tools/make-release.sh` signs it (until then `tools/esp32_fw_dist.py check` says firmware.json's `radio_third_party`
is not the pins). These are community builds, not tested on this board by ZIGMon; a coordinator image with a new
major EmberZNet / EZSP version may need a newer Zigbee2MQTT (its `ember` adapter) before a gateway that runs the
network is switched to it.

The workflow needs the repository setting **Settings -> Actions -> General -> Workflow permissions -> "Allow GitHub
Actions to create and approve pull requests"**; it asks only for `contents: write` and `pull-requests: write` (in the
job that opens the pull request), its actions are pinned by commit SHA, and a pull request opened with the run's own
token starts no other workflow. Tested by `test/review563_radio_images_watch.py`.
