TARGET := ds-intelligence
BUILD := build
OFILES := $(BUILD)/main.o
ARCH := -march=armv5te -mtune=arm946e-s -mthumb
GAME_TITLE := DS Intelligence
GAME_SUBTITLE1 := Tiny local language models
GAME_SUBTITLE2 := https://github.com/NILKNARFGonzo/ds-intelligence
GAME_CODE := DSAI
MAKER_CODE := 01
GAME_HEADER_TITLE := DS INTEL
HOST_CXX ?= c++

CFLAGS := -g -O3 -Wall -Wextra -ffunction-sections -fdata-sections $(ARCH)
CFLAGS += -DDS -DARM9
CXXFLAGS := $(CFLAGS) -std=gnu++11
ASFLAGS := -g $(ARCH)
LDFLAGS := -specs=ds_arm9.specs -g $(ARCH) -Wl,-Map,$(TARGET).map
LIBS := -lnds9 -lm

HOST_GOALS := clean host-smoke models regenerate-models
ifneq ($(MAKECMDGOALS),)
ifneq ($(filter-out $(HOST_GOALS),$(MAKECMDGOALS)),)
else
HOST_ONLY := 1
endif
endif

ifneq ($(HOST_ONLY),1)
ifeq ($(strip $(DEVKITPRO)),)
$(error Set DEVKITPRO to your devkitPro installation)
endif
DEVKITARM ?= $(DEVKITPRO)/devkitARM
LIBDIRS := $(DEVKITPRO)/libnds $(DEVKITPRO)/portlibs/nds $(DEVKITPRO)/portlibs/armv5te
LIBPATHS := $(foreach dir,$(LIBDIRS),-L$(dir)/lib)
CPPFLAGS += -I$(DEVKITPRO)/libnds/include -I$(DEVKITPRO)/portlibs/nds/include
CPPFLAGS += -I$(BUILD)
LD = $(CXX)
include $(DEVKITARM)/ds_rules
endif

.DEFAULT_GOAL := all
.DELETE_ON_ERROR:

MODEL_STAMP := $(BUILD)/models.stamp
MODEL_FILES := $(wildcard models/runtime/*.bin)
ROM_ASSETS_HEADER := $(BUILD)/rom_assets.h
ROM_ASSETS_MANIFEST := $(BUILD)/rom_assets.json
PACKAGE_DIR := $(BUILD)/package

.PHONY: all clean models host-smoke package regenerate-models

all: package

models: $(MODEL_STAMP)

$(MODEL_STAMP): Makefile $(MODEL_FILES)
	mkdir -p $(BUILD)/models
	cp $(MODEL_FILES) $(BUILD)/models/
	touch $@

$(ROM_ASSETS_HEADER): generate_rom_assets.py $(MODEL_FILES) | $(BUILD)
	python3 generate_rom_assets.py $(ROM_ASSETS_HEADER) $(ROM_ASSETS_MANIFEST)

$(ROM_ASSETS_MANIFEST): $(ROM_ASSETS_HEADER)
	@test -f $@ || python3 generate_rom_assets.py $(ROM_ASSETS_HEADER) $@

regenerate-models:
	python3 download_models.py
	python3 convert_models.py
	cp build/models/*.bin models/runtime/

$(BUILD):
	mkdir -p $@

$(BUILD)/main.o: source/main.cpp $(ROM_ASSETS_HEADER) | $(BUILD)
	$(CXX) -MMD -MP -MF $(BUILD)/main.d $(_EXTRADEFS) $(CPPFLAGS) $(CXXFLAGS) -c $< -o $@

$(TARGET).elf: $(OFILES)

$(TARGET).nds: $(TARGET).elf $(ROM_ASSETS_MANIFEST) pack_rom.py
	ndstool -c $@ -9 $(TARGET).elf $(_ARM7_ELF) -g $(GAME_CODE) $(MAKER_CODE) "$(GAME_HEADER_TITLE)" -b $(GAME_ICON) "$(GAME_TITLE);$(GAME_SUBTITLE1);$(GAME_SUBTITLE2)"
	python3 pack_rom.py $@ $(ROM_ASSETS_MANIFEST)

package: $(TARGET).nds
	mkdir -p $(PACKAGE_DIR)
	cp $(TARGET).nds $(PACKAGE_DIR)/
	cp README.md $(PACKAGE_DIR)/
	cp LICENSE $(PACKAGE_DIR)/
	cp models/THIRD_PARTY_NOTICES.md $(PACKAGE_DIR)/
	python3 verify_rom.py $(TARGET).nds $(ROM_ASSETS_MANIFEST)

host-smoke: $(MODEL_STAMP)
	mkdir -p $(BUILD)
	$(HOST_CXX) -O2 -std=gnu++11 -o $(BUILD)/$(TARGET)-host source/main.cpp -lm
	python3 test_smoke.py

clean:
	rm -rf $(BUILD) $(TARGET).elf $(TARGET).nds $(TARGET).map $(TARGET).lst

-include $(BUILD)/main.d
