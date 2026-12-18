# ZIGMon radio - EFR32MG26 firmware, built from the Simplicity SDK sources without SLC.
#   make SDK=<simplicity_sdk dir>          the .elf, .bin and .gbl in build/
#   make test                              the native tests (host gcc): protocol, framing, pins, the radio on a RAIL stub, GBL
# tools/build-efr32.sh fetches the pinned SDK and toolchain and runs this.
SDK ?= $(HOME)/.cache/zigmon-efr32/sdk/v2025.6.2
CROSS ?= arm-none-eabi-
CC := $(CROSS)gcc
OBJCOPY := $(CROSS)objcopy
SIZE := $(CROSS)size
PYTHON ?= python3
PART := EFR32MG26B420F3200IM48
VERSION := $(shell sed -n 's/^\#define ZR_VER_MAJOR \([0-9]*\)/\1/p' src/zr_app.h).$(shell sed -n 's/^\#define ZR_VER_MINOR \([0-9]*\)/\1/p' src/zr_app.h).$(shell sed -n 's/^\#define ZR_VER_PATCH \([0-9]*\)/\1/p' src/zr_app.h)
B := build

P := $(SDK)/platform
RAIL := $(P)/radio/rail_lib

# Our own sources: built with every warning on, -Werror
OWN := src/hal_efr32.c src/zr_radio.c src/zr_app.c src/zr_ext.c src/zr_frame.c src/zr_pins.c src/app_props.c src/sdk_glue.c
# The SDK's (and the radio configurator's output): built quietly, as the SDK ships them
SDKSRC := \
  $(P)/Device/SiliconLabs/EFR32MG26/Source/startup_efr32mg26.c \
  $(P)/Device/SiliconLabs/EFR32MG26/Source/system_efr32mg26.c \
  $(P)/emlib/src/em_cmu.c $(P)/emlib/src/em_emu.c $(P)/emlib/src/em_gpio.c $(P)/emlib/src/em_usart.c \
  $(P)/emlib/src/em_system.c $(P)/emlib/src/em_ldma.c $(P)/emlib/src/em_prs.c $(P)/emlib/src/em_wdog.c \
  $(P)/common/src/sl_core_cortexm.c \
  $(RAIL)/plugin/pa-conversions/pa_conversions_efr32.c $(RAIL)/plugin/pa-conversions/pa_curves_efr32.c \
  $(RAIL)/plugin/rail_util_built_in_phys/sl_rail_phy_overrides.c \
  $(RAIL)/plugin/rail_util_built_in_phys/efr32xg26/sl_rail_ble_config_39MHz.c \
  $(RAIL)/plugin/rail_util_built_in_phys/efr32xg26/sl_rail_ieee802154_config_39MHz.c \
  $(RAIL)/plugin/rail_util_built_in_phys/efr32xg26/sl_rail_rfsense_ook_config_39MHz.c \
  radio/rail_config.c
LIBRAIL := $(RAIL)/autogen/librail_release/librail_efr32xg26_gcc_release.a

INC = -Iconfig -Isrc -Iradio $(addprefix -isystem ,$(SDKINC))
SDKINC := \
  $(P)/Device/SiliconLabs/EFR32MG26/Include $(P)/CMSIS/Core/Include $(P)/common/inc $(P)/emlib/inc \
  $(P)/common/config $(P)/bootloader $(P)/peripheral/inc \
  $(RAIL)/common $(RAIL)/chip/efr32/efr32xg2x $(RAIL)/protocol/ble $(RAIL)/protocol/ieee802154 \
  $(RAIL)/plugin/pa-conversions $(RAIL)/plugin/pa-conversions/efr32xg26 \
  $(RAIL)/plugin/rail_util_built_in_phys/efr32xg26

ARCH := -mcpu=cortex-m33 -mthumb -mfpu=fpv5-sp-d16 -mfloat-abi=hard -mcmse
DEFS := -D$(PART)=1 -DSL_APP_PROPERTIES=1 -D__START=main -DHFXO_FREQ=39000000UL -DSL_RAIL_LIB_MULTIPROTOCOL_SUPPORT=0 \
  -DSL_RAIL_UTIL_PA_CONFIG_HEADER='"sl_rail_util_pa_config.h"'
CFLAGS := $(ARCH) $(DEFS) $(INC) -std=c11 -Os -g -ffunction-sections -fdata-sections -fno-common
OWNWARN := -Wall -Wextra -Wpedantic -Wshadow -Wstrict-prototypes -Wmissing-prototypes -Wno-unused-parameter -Werror
SDKWARN := -w
LDFLAGS := $(ARCH) -T efr32mg26_app.ld -Wl,--gc-sections -Wl,-Map=$(B)/zigmon-radio.map --specs=nano.specs --specs=nosys.specs

OWNOBJ := $(patsubst %.c,$(B)/own/%.o,$(notdir $(OWN)))
SDKOBJ := $(patsubst %.c,$(B)/sdk/%.o,$(notdir $(SDKSRC)))
vpath %.c $(sort $(dir $(OWN) $(SDKSRC)))

.PHONY: all clean test check-sdk
all: check-sdk $(B)/zigmon-radio.gbl

check-sdk:
	@test -f $(LIBRAIL) || { echo "Simplicity SDK not found at $(SDK) (tools/build-efr32.sh fetches it)"; exit 1; }

$(B)/own/%.o: %.c | $(B)/own
	$(CC) $(CFLAGS) $(OWNWARN) -c $< -o $@
$(B)/sdk/%.o: %.c | $(B)/sdk
	$(CC) $(CFLAGS) $(SDKWARN) -c $< -o $@
$(B)/own $(B)/sdk:
	mkdir -p $@

$(B)/zigmon-radio.elf: $(OWNOBJ) $(SDKOBJ) $(LIBRAIL) efr32mg26_app.ld
	$(CC) $(LDFLAGS) $(OWNOBJ) $(SDKOBJ) -Wl,--start-group $(LIBRAIL) -lc -lm -Wl,--end-group -o $@
	$(SIZE) $@

$(B)/zigmon-radio.bin: $(B)/zigmon-radio.elf
	$(OBJCOPY) -O binary $< $@

$(B)/zigmon-radio.gbl: $(B)/zigmon-radio.bin tools/gbl.py
	$(PYTHON) tools/gbl.py create --bin $< --address 0x08006000 --out $@
	$(PYTHON) tools/gbl.py info $@

# ---- native tests: the same protocol sources, compiled for the host ----
HOSTCC ?= gcc
HOSTFLAGS := -std=c11 -O1 -g -Wall -Wextra -Wpedantic -Wshadow -Wno-unused-parameter -Werror -Isrc
test:
	mkdir -p $(B)/host
	$(HOSTCC) $(HOSTFLAGS) tests/test_zr.c tests/host_hal.c src/zr_app.c src/zr_ext.c src/zr_frame.c src/zr_pins.c -o $(B)/host/test_zr
	$(B)/host/test_zr
	$(HOSTCC) $(HOSTFLAGS) -Itests/stub tests/test_radio.c tests/rail_stub.c src/zr_radio.c src/zr_app.c src/zr_ext.c src/zr_frame.c -o $(B)/host/test_radio
	$(B)/host/test_radio
	$(PYTHON) tests/test_gbl.py

clean:
	rm -rf $(B)
