/* A stand-in for SysConfig's ti_radio_config.h (zigmon_radio.syscfg) for `make check`: the symbols
 * src/zr_ti_phys.h names, declared as SysConfig declares them. Not used by the real build. */
#ifndef _TI_RADIO_CONFIG_H_
#define _TI_RADIO_CONFIG_H_
#include <ti/devices/DeviceFamily.h>
#include DeviceFamily_constructPath(driverlib/rf_mailbox.h)
#include DeviceFamily_constructPath(driverlib/rf_common_cmd.h)
#include DeviceFamily_constructPath(driverlib/rf_ble_cmd.h)
#include DeviceFamily_constructPath(driverlib/rf_ieee_cmd.h)
#include DeviceFamily_constructPath(driverlib/rf_prop_cmd.h)
#include <ti/drivers/rf/RF.h>
extern RF_TxPowerTable_Entry txPowerTable_2400_pa5_20[];
extern RF_Mode RF_prop_bt5le1m_0;
extern rfc_CMD_BLE5_RADIO_SETUP_PA_t RF_cmdBle5RadioSetup_bt5le1m_0;
extern RF_Mode RF_prop_ieee154_1;
extern rfc_CMD_RADIO_SETUP_PA_t RF_cmdRadioSetup_ieee154_1;
extern RF_Mode RF_prop_2gfsk250kbps_2;
extern rfc_CMD_PROP_RADIO_DIV_SETUP_PA_t RF_cmdPropRadioDivSetup_2gfsk250kbps_2;
#endif
