.SUFFIXES:
.DEFAULT_GOAL := all

ifeq ($(strip $(DEVKITPRO)),)
$(error Set DEVKITPRO to your devkitPro installation)
endif

TOPDIR ?= $(CURDIR)
include $(DEVKITPRO)/libnx/switch_rules

TARGET := netease
BUILD := build
APP_TITLE := NetEase Music BG
APP_AUTHOR := NeteaseTV Switch contributors
APP_VERSION := 1.0.0
SOURCES := source
INCLUDES := ../common
include $(TOPDIR)/../../third_party/libultrahand/ultrahand.mk

ARCH := -march=armv8-a+simd+crc+crypto -mtune=cortex-a57 -mtp=soft -fPIE
UI_OVERRIDE_PATH := /config/netease-bg/
CPPFLAGS += $(INCLUDE) -D__SWITCH__ -DAPP_VERSION='"$(APP_VERSION)"' \
	-DUI_OVERRIDE_PATH='"$(UI_OVERRIDE_PATH)"' -DUSE_EXCEPTION_WRAP=1 -DUSING_WIDGET_DIRECTIVE=0
CFLAGS := -g -Os -Wall -flto=auto -ffunction-sections -fdata-sections -fno-strict-aliasing $(ARCH)
CXXFLAGS := $(CFLAGS) -std=gnu++23 -fno-exceptions -fno-rtti -fno-unwind-tables \
	-fno-asynchronous-unwind-tables -Wno-dangling-else
LDFLAGS := -specs=$(DEVKITPRO)/libnx/switch.specs $(ARCH) -flto=auto -Wl,--gc-sections \
	-Wl,-Map,netease.map -Wl,-wrap,__cxa_throw -Wl,-wrap,_Unwind_Resume \
	-Wl,-wrap,__gxx_personality_v0
LIBS := -lcurl -lminizip -lz -lmbedtls -lmbedx509 -lmbedcrypto -lnx
LIBPATHS := -L$(PORTLIBS)/lib -L$(LIBNX)/lib
LD := $(CXX)

.PHONY: all clean
ifneq ($(CURDIR),$(TOPDIR)/$(BUILD))
export TOPDIR := $(CURDIR)
export OUTPUT := $(CURDIR)/$(TARGET)
export DEPSDIR := $(CURDIR)/$(BUILD)
export VPATH := $(foreach dir,$(SOURCES),$(abspath $(dir)))
export INCLUDE := $(foreach dir,$(INCLUDES),-isystem $(abspath $(dir))) \
	-isystem $(PORTLIBS)/include -isystem $(LIBNX)/include
export OFILES := $(foreach dir,$(SOURCES),$(notdir $(patsubst %.cpp,%.o,$(wildcard $(dir)/*.cpp)))) \
	$(foreach dir,$(SOURCES),$(notdir $(patsubst %.c,%.o,$(wildcard $(dir)/*.c))))

all:
	@mkdir -p $(BUILD)
	@$(MAKE) --no-print-directory -C $(BUILD) -f $(TOPDIR)/Makefile

clean:
	@rm -rf $(BUILD) $(TARGET).ovl $(TARGET).elf $(TARGET).nacp
else
APP_SOURCES := $(wildcard $(TOPDIR)/source/*.c $(TOPDIR)/source/*.cpp)
APP_OFILES := $(notdir $(addsuffix .o,$(basename $(APP_SOURCES))))
$(APP_OFILES): private CFLAGS += -Wextra
$(APP_OFILES): private CXXFLAGS += -Wextra

all: $(OUTPUT).ovl

$(OUTPUT).ovl: $(OUTPUT).elf $(OUTPUT).nacp
	@elf2nro $< $@ --nacp=$(OUTPUT).nacp
	@printf 'ULTR' >> $@
	@echo built ... $(notdir $@)

$(OUTPUT).elf: $(OFILES)
-include $(OFILES:.o=.d)
endif
