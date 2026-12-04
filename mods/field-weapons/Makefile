WINCXX ?= i686-w64-mingw32-g++
FLAGS := -std=c++17 -O2 -Wall -Wextra -Werror
VERSION := 1.2.0-r6
CLASSIC_VERSION := 1.2.0-r11
PLUGIN := build/NVSE/Plugins/TTWVRFieldWeapons.dll
ZIP := build/TTWVR-Field-Weapons-$(VERSION).zip

all: $(PLUGIN)
$(PLUGIN): Makefile $(wildcard src/*.cpp src/*.h)
	mkdir -p $(@D)
	$(WINCXX) $(FLAGS) -DFIELD_WEAPONS_VERSION='"$(VERSION)"' -static -shared -s src/Plugin.cpp src/Host.cpp src/Stagger.cpp src/NpcThrow.cpp -o $@
test: tests/Motion.cpp src/Motion.h src/Impact.h src/HolsterGrace.h
	mkdir -p build
	$(CXX) $(FLAGS) tests/Motion.cpp -o build/test-motion
	./build/test-motion
build/test-host.exe: tests/Host.cpp src/Host.cpp src/Host.h src/HostLayout.h src/DropFloor.h src/Game.h src/Motion.h
	mkdir -p build
	$(WINCXX) $(FLAGS) -municode -static tests/Host.cpp src/Host.cpp -o $@
build/NVSE/Plugins/TTWVRFieldWeapons.ini: TTWVRFieldWeapons.ini
	mkdir -p $(@D)
	cp $< $@
package: $(PLUGIN) build/NVSE/Plugins/TTWVRFieldWeapons.ini test
	cd build && zip -q -X -FS $(notdir $(ZIP)) NVSE/Plugins/TTWVRFieldWeapons.dll NVSE/Plugins/TTWVRFieldWeapons.ini
.PHONY: all test package

CLASSIC_PLUGIN := build/classic/NVSE/Plugins/TTWVRFieldWeapons.dll
CLASSIC_INI := build/classic/NVSE/Plugins/TTWVRFieldWeaponsClassic.ini
$(CLASSIC_PLUGIN): Makefile $(wildcard src/*.cpp src/*.h)
	mkdir -p $(@D)
	$(WINCXX) $(FLAGS) -DFIELD_WEAPONS_CLASSIC -DFIELD_WEAPONS_VERSION='"$(CLASSIC_VERSION)-classic"' -static -shared -s src/Plugin.cpp src/Host.cpp src/Stagger.cpp src/NpcThrow.cpp src/BodyTrace.cpp src/LeftFist.cpp -o $@
$(CLASSIC_INI): TTWVRFieldWeaponsClassic.ini
	mkdir -p $(@D)
	cp $< $@
FIST_ASSETS := $(addprefix meshes/TTWVRFieldWeapons/,left-power-fist.nif right-power-fist.nif)
$(addprefix build/classic/,$(FIST_ASSETS)) &: tools/left_power_fist.py
	@test -n "$(TTWVR_MESHES)" || { echo "Set TTWVR_MESHES to the installed meshes directory to build the left glove."; exit 1; }
	$(or $(ASSET_PYTHON),python3) $< "$(TTWVR_MESHES)" build/classic/meshes/TTWVRFieldWeapons
classic: $(addprefix build/classic/,$(FIST_ASSETS)) $(CLASSIC_PLUGIN) $(CLASSIC_INI) test
	cd build/classic && zip -q -X -FS ../TTWVR-Field-Weapons-Classic-$(CLASSIC_VERSION).zip NVSE/Plugins/TTWVRFieldWeapons.dll NVSE/Plugins/TTWVRFieldWeaponsClassic.ini $(FIST_ASSETS)
.PHONY: classic
build/test-classic-host.exe: src/LeftFist.h src/LeftFist.cpp src/BodyTrace.h src/BodyTrace.cpp Makefile tests/Host.cpp src/Host.cpp src/Host.h src/HostLayout.h src/DropFloor.h src/Game.h src/Motion.h
	mkdir -p $(@D)
	$(WINCXX) $(FLAGS) -DFIELD_WEAPONS_CLASSIC -DFIELD_WEAPONS_HOST_TEST -municode -static tests/Host.cpp src/Host.cpp src/BodyTrace.cpp src/LeftFist.cpp -o $@
