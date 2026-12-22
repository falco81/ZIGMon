/* ZIGMon radio (TI CC2652P) - the names SysConfig gives the radio settings of zigmon_radio.syscfg (the custom RF
 * module: one PHY per protocol, its code export on "Automatic": <name>_<phy>_<index of its code export instance>).
 * Only this file names them; zr_radio_ti.c uses the ZR_TI_* below. Generated into ti_radio_config.h:
 *   BLE 5, 1 Mbps (bt5le1m)                     the BLE5 radio setup; every BLE PHY (1M, coded) runs on it
 *   IEEE 802.15.4 (ieee154)                     CMD_RADIO_SETUP_PA in IEEE mode
 *   proprietary 2.4 GHz 250 kbps 2-GFSK (2gfsk250kbps)  CMD_PROP_RADIO_DIV_SETUP_PA: the base of our GFSK PHYs
 *   the 2.4 GHz PA table, standard and 20 dBm PA together (the LAUNCHXL-CC1352P-2 RF design, "combined") */
#ifndef ZR_TI_PHYS_H
#define ZR_TI_PHYS_H

#include "ti_radio_config.h"

#define ZR_TI_BLE_MODE RF_prop_bt5le1m_0
#define ZR_TI_BLE_SETUP RF_cmdBle5RadioSetup_bt5le1m_0
#define ZR_TI_IEEE_MODE RF_prop_ieee154_1
#define ZR_TI_IEEE_SETUP RF_cmdRadioSetup_ieee154_1
#define ZR_TI_PROP_MODE RF_prop_2gfsk250kbps_2
#define ZR_TI_PROP_SETUP RF_cmdPropRadioDivSetup_2gfsk250kbps_2
#define ZR_TI_PA_TABLE txPowerTable_2400_pa5_20

#endif
