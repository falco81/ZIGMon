# ZIGMon radio for the TI CC2652P (SMLIGHT SLZB-06U), built with TI's tools without a CCS project:
#   make SDK=<SimpleLink F2 SDK 8.30.01.01> SYSCONFIG=<sysconfig_cli.sh> CGT=<TI Arm Clang dir> [B=<build dir>]
#       SysConfig (zigmon_radio.syscfg) -> $(B)/syscfg, TI Arm Clang -> $(B)/zigmon-radio-cc2652p-<version>.out / .hex
#   make check SDK=<SDK sources>     our sources against the SDK's headers with the host's arm-none-eabi-gcc (stand-ins for
#                                    the SysConfig outputs in check/): a quick check without TI's tools
# build.sh installs the tools and runs this (.github/workflows/zigmon-radio-ti.yml).
SDK ?= $(HOME)/ti/simplelink_cc13xx_cc26xx_sdk_8_30_01_01
SYSCONFIG ?= sysconfig_cli.sh
CGT ?= $(HOME)/ti/ccs2010/ccs/tools/compiler/ti-cgt-armllvm_4.0.2.LTS
B ?= build
EFR := ../../efr32/src
VERSION := $(shell sed -n 's/^\#define ZR_VER_MAJOR \([0-9]*\)/\1/p' $(EFR)/zr_app.h).$(shell sed -n 's/^\#define ZR_VER_MINOR \([0-9]*\)/\1/p' $(EFR)/zr_app.h).$(shell sed -n 's/^\#define ZR_VER_PATCH \([0-9]*\)/\1/p' $(EFR)/zr_app.h)
NAME := zigmon-radio-cc2652p-$(VERSION)

CC := $(CGT)/bin/tiarmclang
OBJCOPY := $(CGT)/bin/tiarmobjcopy
GEN := $(B)/syscfg

# ours (with every warning, -Werror), the portable protocol logic shared with the EFR32 build, then SysConfig's
# outputs and the SDK's NoRTOS start-up (quietly, as TI ships them)
OWN := src/hal_cc26xx.c src/zr_radio_ti.c $(EFR)/zr_app.c $(EFR)/zr_frame.c $(EFR)/zr_ext.c
GENSRC := $(GEN)/ti_drivers_config.c $(GEN)/ti_radio_config.c $(GEN)/ti_devices_config.c
SDKSRC := $(SDK)/kernel/nortos/startup/startup_cc13x2_cc26x2_ticlang.c

ARCH := -mcpu=cortex-m4 -march=armv7e-m -mthumb -mfloat-abi=hard -mfpu=fpv4-sp-d16 -mlittle-endian
CFLAGS := $(ARCH) -Oz -gdwarf-3 -std=c11 -ffunction-sections -fdata-sections -DDeviceFamily_CC13X2 \
  -Isrc -I$(EFR) -I$(GEN) -isystem $(SDK)/source -isystem $(SDK)/kernel/nortos -isystem $(SDK)/kernel/nortos/posix
OWNWARN := -Wall -Wextra -Wshadow -Wstrict-prototypes -Wmissing-prototypes -Wno-unused-parameter -Werror
LFLAGS := $(ARCH) -Wl,-m,$(B)/$(NAME).map -Wl,-i$(SDK)/source -Wl,-i$(SDK)/kernel/nortos -Wl,-i$(GEN) \
  -Wl,-i$(CGT)/lib -Wl,--reread_libs -Wl,--warn_sections -Wl,--diag_wrap=off -Wl,--display_error_number \
  -Wl,-x -Wl,-c

OWNOBJ := $(patsubst %.c,$(B)/own/%.o,$(notdir $(OWN)))
GENOBJ := $(patsubst %.c,$(B)/gen/%.o,$(notdir $(GENSRC) $(SDKSRC)))
vpath %.c src $(EFR) $(GEN) $(SDK)/kernel/nortos/startup

.PHONY: all clean check
all: $(B)/$(NAME).hex

$(GEN)/.done: zigmon_radio.syscfg
	@mkdir -p $(GEN)
	$(SYSCONFIG) --script $(abspath zigmon_radio.syscfg) -o $(abspath $(GEN)) --compiler ticlang \
	  --product $(SDK)/.metadata/product.json
	@touch $@
$(GENSRC): $(GEN)/.done

$(B)/own/%.o: %.c $(GEN)/.done
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) @$(GEN)/ti_utils_build_compiler.opt $(OWNWARN) -c $< -o $@

$(B)/gen/%.o: %.c $(GEN)/.done
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) @$(GEN)/ti_utils_build_compiler.opt -c $< -o $@

$(B)/$(NAME).out: $(OWNOBJ) $(GENOBJ) cc13x2_cc26x2_zigmon.cmd
	$(CC) $(LFLAGS) $(OWNOBJ) $(GENOBJ) -Wl,-l$(GEN)/ti_utils_build_linker.cmd.genlibs \
	  -Wl,-l$(SDK)/source/ti/devices/cc13x2_cc26x2/driverlib/bin/ticlang/driverlib.lib \
	  -Wl,cc13x2_cc26x2_zigmon.cmd -llibc.a -o $@

$(B)/$(NAME).hex: $(B)/$(NAME).out
	$(OBJCOPY) -O ihex $< $@

clean:
	rm -rf $(B)

# without TI's tools: our sources compile against the SDK's headers (arm-none-eabi-gcc, the same warnings)
check:
	@for f in $(OWN); do \
	  arm-none-eabi-gcc -fsyntax-only -mcpu=cortex-m4 -mthumb -mfloat-abi=hard -mfpu=fpv4-sp-d16 -std=c11 \
	    -DDeviceFamily_CC13X2 -Wall -Wextra -Wpedantic -Wshadow -Wstrict-prototypes -Wmissing-prototypes \
	    -Wno-unused-parameter -Werror -Icheck -Isrc -I$(EFR) -isystem $(SDK)/source -isystem $(SDK)/kernel/nortos \
	    -isystem $(SDK)/kernel/nortos/posix $$f || exit 1; echo "ok $$f"; done
