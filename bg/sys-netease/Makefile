.SUFFIXES:
.DEFAULT_GOAL := all

ifeq ($(strip $(DEVKITPRO)),)
$(error Set DEVKITPRO to your devkitPro installation)
endif

TOPDIR ?= $(CURDIR)
CONFIG_JSON := sys-netease.json
export APP_JSON := $(TOPDIR)/$(CONFIG_JSON)
include $(DEVKITPRO)/libnx/switch_rules

TARGET := exefs
BUILD := build
ARCH := -march=armv8-a+crc+crypto -mtune=cortex-a57 -mtp=soft -fPIE
CXXFLAGS := -g -Os -Wall -Wextra -std=gnu++17 -flto=auto -ffunction-sections -fdata-sections \
	-fno-exceptions -fno-rtti -fno-unwind-tables -fno-asynchronous-unwind-tables \
	$(ARCH) -D__SWITCH__ -I$(TOPDIR)/../common -isystem $(TOPDIR)/../../third_party \
	-isystem $(LIBNX)/include -isystem $(PORTLIBS)/include
LDFLAGS := -specs=$(DEVKITPRO)/libnx/switch.specs $(ARCH) -flto=auto -Wl,--gc-sections,--strip-debug \
	-Wl,-Map,sys-netease.map
LIBS := -lmbedtls -lmbedx509 -lmbedcrypto -lnx -lm
LIBPATHS := -L$(PORTLIBS)/lib -L$(LIBNX)/lib
LD := $(CXX)

.PHONY: all clean
ifneq ($(CURDIR),$(TOPDIR)/$(BUILD))
export TOPDIR := $(CURDIR)
export OUTPUT := $(CURDIR)/$(TARGET)
export DEPSDIR := $(CURDIR)/$(BUILD)
all:
	@mkdir -p $(BUILD)
	@$(MAKE) --no-print-directory -C $(BUILD) -f $(TOPDIR)/Makefile

clean:
	@rm -rf $(BUILD) $(TARGET).nsp $(TARGET).nso $(TARGET).npdm $(TARGET).elf
else
VPATH := $(TOPDIR)/source
OFILES := main.o bg_queue.o bg_player.o bg_net.o
all: $(OUTPUT).nsp
$(OUTPUT).elf: $(OFILES)
$(OUTPUT).nso: $(OUTPUT).elf
$(OUTPUT).npdm: $(APP_JSON)
$(OUTPUT).nsp: $(OUTPUT).nso $(OUTPUT).npdm

-include $(OFILES:.o=.d)
endif
