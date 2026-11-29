/* ZIGMon radio - the HFXO as the SDK's built-in PHY selection (sl_rail_phy_overrides.c) reads it.
 * 39 MHz: the EFR32xG26 reference design's crystal; assumed for the SLZB-06Mg26U (efr32/README.md). */
#ifndef SL_DEVICE_INIT_HFXO_CONFIG_H
#define SL_DEVICE_INIT_HFXO_CONFIG_H
#define SL_DEVICE_INIT_HFXO_MODE cmuHfxoOscMode_Crystal
#define SL_DEVICE_INIT_HFXO_FREQ 39000000
#define SL_DEVICE_INIT_HFXO_PRECISION 50
#define SL_DEVICE_INIT_HFXO_CTUNE 140
#endif
