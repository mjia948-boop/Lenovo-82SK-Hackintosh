SDK := $(shell xcrun --show-sdk-path)
KLIB := $(SDK)/usr/lib
DEPS ?= deps
LILU_DIR ?= $(DEPS)/Lilu-1.7.2/Lilu
MKSDK_INC ?= $(DEPS)/MacKernelSDK/Headers

CXX := clang++
KEXT_CXXFLAGS := -arch x86_64 -mkernel -mmacosx-version-min=15.5 -O2 -std=c++17 \
	-Wall -Wextra -Werror -Wno-deprecated-declarations -Wno-unused-parameter \
	-fno-rtti -fno-exceptions -fno-builtin -fno-common -nostdlib \
	-DPRODUCT_NAME=ADLHWPScale -DMODULE_VERSION=1.2.0 -DLILU_KEXTPATCH_SUPPORT=1 \
	-I$(LILU_DIR) -isystem $(MKSDK_INC)
KEXT_LDFLAGS := -arch x86_64 -mkernel -mmacosx-version-min=15.5 -nostdlib \
	-Xlinker -kext -L$(KLIB) -lkmodc++ -lkmod

BUILD_DIR := build
KEXT_DIR := $(BUILD_DIR)/ADLHWPScaleTahoe.kext
KEXT_MACOS := $(KEXT_DIR)/Contents/MacOS
KEXT_BIN := $(KEXT_MACOS)/ADLHWPScale

.PHONY: all clean deps

all: $(KEXT_BIN) $(BUILD_DIR)/check-adlhwp $(BUILD_DIR)/plugin.uuid

deps:
	sh scripts/deps.sh

$(BUILD_DIR)/plugin.uuid: $(KEXT_BIN)
	xcrun dwarfdump --uuid $< | awk '/^UUID: .* [(]x86_64[)]/ {print $$2; found++} END {exit (found!=1)}' > $@.tmp
	mv $@.tmp $@


$(KEXT_BIN): src/ADLHWPScale.cpp src/guard.hpp $(LILU_DIR)/Library/plugin_start.cpp Info.plist Makefile LICENSE.Lilu
	@mkdir -p $(KEXT_MACOS)
	$(CXX) $(KEXT_CXXFLAGS) -c $(LILU_DIR)/Library/plugin_start.cpp -o $(BUILD_DIR)/plugin_start.o
	$(CXX) $(KEXT_CXXFLAGS) -c src/ADLHWPScale.cpp -o $(BUILD_DIR)/ADLHWPScale.o
	$(CXX) $(KEXT_LDFLAGS) $(BUILD_DIR)/plugin_start.o $(BUILD_DIR)/ADLHWPScale.o -o $(KEXT_BIN)
	cp Info.plist $(KEXT_DIR)/Contents/Info.plist
	@mkdir -p $(KEXT_DIR)/Contents/Resources
	cp LICENSE.Lilu $(KEXT_DIR)/Contents/Resources/LICENSE.Lilu
	chmod 755 $(KEXT_BIN)
	chmod 644 $(KEXT_DIR)/Contents/Info.plist $(KEXT_DIR)/Contents/Resources/LICENSE.Lilu
	chmod 755 $(KEXT_DIR) $(KEXT_DIR)/Contents $(KEXT_MACOS) $(KEXT_DIR)/Contents/Resources

.PHONY: test
test: all
	python3 tests/replay.py
	python3 tests/control.py

clean:
	rm -rf ./build

$(BUILD_DIR)/check-adlhwp: src/check-adlhwp.cpp src/guard.hpp
	@mkdir -p $(BUILD_DIR)
	$(CXX) -std=c++17 -O2 -arch x86_64 -mmacosx-version-min=15.5 -Wall -Wextra -Werror $< -o $@
	chmod 755 $@
