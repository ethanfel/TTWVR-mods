CXX32 ?= i686-w64-mingw32-g++
DLL = build/NVSE/Plugins/TTWVRAdvancedHolsters.dll
FLAGS = -std=c++17 -O2 -Wall -Wextra -Werror
GESTURE_HEADERS = GameReach.h GestureGame.inc calibrator/Reach.h calibrator/Hover.h calibrator/BodyHeading.h calibrator/Profile.h
all: $(DLL)
$(DLL): $(GESTURE_HEADERS) Plugin.cpp Controls.h HostLayout.h WheelCleanup.h ../../shared/ControllerPoll.h
	mkdir -p $(dir $@)
	$(CXX32) $(FLAGS) -static -shared -s Plugin.cpp -o $@
test: $(DLL)
	$(CXX) $(FLAGS) tests/controls.cpp -o build/test-controls
	./build/test-controls
	$(CXX) $(FLAGS) tests/gestures.cpp -o build/test-gestures
	./build/test-gestures
package: test
	cp -r Data/. build/
	cd build && zip -q -FS TTWVR-Advanced-Holsters-1.3.4-r1.zip meta.ini NVSE/Plugins/TTWVRAdvancedHolsters.dll NVSE/Plugins/TTWVRAdvancedHolsters.ini
.PHONY: all test package

build/lab.dll: $(GESTURE_HEADERS) Plugin.cpp Controls.h HostLayout.h WheelCleanup.h ../../shared/ControllerPoll.h tests/Game.inc
	mkdir -p build
	$(CXX32) $(FLAGS) -DHOLSTER_GAME_TEST -static -shared -s Plugin.cpp -o $@

FIELD_LIGHTS ?= ../..
FIELD_REV = f8e2f53547031aad43857bd6f96e6d93c83bc38d
BRIDGE = build/flare-bridge/NVSE/Plugins/TTWVRFieldLights.dll
$(BRIDGE): compat/field-lights-r12.patch Makefile
	mkdir -p build/field-src $(dir $@)
	git -C "$(FIELD_LIGHTS)" archive --output="$(abspath build/field-src.tar)" $(FIELD_REV) src
	tar -xf build/field-src.tar -C build/field-src
	cd build/field-src && patch -s -p1 < ../../compat/field-lights-r12.patch
	$(CXX32) $(FLAGS) -static -shared -s build/field-src/src/*.cpp -o $@
flare-bridge: $(BRIDGE)
	cp compat/meta.ini build/flare-bridge/meta.ini
	cd build/flare-bridge && zip -q -FS ../TTWVR-Advanced-Holsters-Field-Lights-r12.zip meta.ini NVSE/Plugins/TTWVRFieldLights.dll
.PHONY: flare-bridge

SORTZIP = build/TTWVR-Advanced-Sorting-1.3.4-r1.zip
SORTSRC = sorting/Plugin.cpp sorting/Menus.cpp sorting/Legend.cpp sorting/HomeStorage.cpp
SORTHEAD = sorting/Sorting.h sorting/Runtime.h ../../shared/ControllerPoll.h
SORTDLL = build/sorting/NVSE/Plugins/TTWVRAdvancedSorting.dll
$(SORTDLL): $(SORTSRC) $(SORTHEAD)
	mkdir -p $(dir $@)
	$(CXX32) $(FLAGS) -static -shared -s $(SORTSRC) -lgdi32 -o $@
sorting-test: $(SORTDLL)
	$(CXX) $(FLAGS) sorting/tests/rules.cpp -o build/test-sorting
	./build/test-sorting
sorting-package: sorting-test
	python3 sorting/package.py $(SORTDLL) $(SORTZIP)
build/sorting-lab.dll: $(SORTSRC) $(SORTHEAD) sorting/tests/Game.inc sorting/tests/Rows.inc sorting/tests/StorageTrade.inc
	mkdir -p build
	$(CXX32) $(FLAGS) -DSORTING_GAME_TEST -static -shared -s $(SORTSRC) -lgdi32 -o $@
.PHONY: sorting-test sorting-package
