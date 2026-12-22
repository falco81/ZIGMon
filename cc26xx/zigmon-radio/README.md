# ZIGMon radio for the CC2652P

This folder is ZIGMon radio (the firmware the EFR32 radios run, `efr32/`) for the SLZB-06U's
CC2652P: the same serial protocol (esp32/PROTOCOL.md section 14, UART 460800 8N1 on DIO12 RX / DIO13 TX) and the same
protocol logic (`efr32/src/zr_app.c`, `zr_frame.c`, `zr_ext.c`, unchanged), over a HAL of its own on TI's RF driver
(`src/hal_cc26xx.c`, `src/zr_radio_ti.c`; no RTOS). It offers BLE advertising receive (1M and coded) and legacy
advertising, IEEE 802.15.4 promiscuous receive and send (ZB_RX, the range test, beacon requests), raw 2-GFSK at 250 kbps,
1 and 2 Mbps, the energy scan with the busy share, the temperature and the self-test; not extended-advertising
following (`ZR_CAP_BLE_EXT`) nor RTS/CTS (`ZR_CAP_FLOW`).

[build.sh](build.sh) installs the same TI tools as the router build, generates the drivers,
radio settings and CCFG with SysConfig from [zigmon_radio.syscfg](zigmon_radio.syscfg) (the CC1352P-2
LaunchPad's board, as Koenkk's images), builds with TI Arm Clang, and checks the image: the CCFG keeps the ROM bootloader
and its backdoor (BL_CONFIG `0xC5FE0FC5`: DIO15, active low), and `tools/ti-image.py` turns it into the whole-flash
binary. [.github/workflows/zigmon-radio-ti.yml](../../.github/workflows/zigmon-radio-ti.yml) runs it and commits
`cc26xx/out/zigmon-radio-cc2652p-<version>.hex` with its `.sha256`. `make -C cc26xx/zigmon-radio check SDK=<SDK sources>`
compiles the sources against the SDK's headers with arm-none-eabi-gcc, without TI's tools.

## Not verified on the board

Built and checked here, not run on an SLZB-06U yet. To test there: the UART (DIO12 / DIO13, 460800) and the EV_BOOT /
INFO exchange; BLE receive on 37-39 (1M and coded) and advertising; 802.15.4 receive on a busy Zigbee channel (frames,
RSSI, LQI from the RSSI, time stamps) and sending (a standalone CMD_FS + CMD_IEEE_TX, no background receive); the energy
scan (RSSI of a BLE receive on a custom frequency, 2400 + n MHz) against the EFR32's; GFSK at 250 kbps (TI's 2.4 GHz
setting with the asked deviation) and, the least certain, at 1 and 2 Mbps (the same setting at those rates with wider RX
filters, the core's default IF); the 20 dBm PA and the TX power the PA table gives; the watchdog (0.75 s, then a reset)
and the crash record across a reset; the switching between PHYs (each switch closes and opens the RF driver client).
