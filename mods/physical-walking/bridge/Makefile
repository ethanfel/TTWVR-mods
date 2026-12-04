CXXWIN ?= i686-w64-mingw32-g++
FLAGS := -std=c++17 -O2 -Wall -Wextra -Werror
OPENXR_HEADERS ?= /usr/include/openxr
OUT := ../build/ttwvr
all: $(OUT)/TTWVRWebcamWalk.dll $(OUT)/WebcamWalkAvatarFace.dll
$(OUT)/WebcamWalkAvatarFace.dll: FaceExport.cpp
	mkdir -p $(OUT)
	$(CXXWIN) $(FLAGS) -static -shared -s -Wl,--kill-at FaceExport.cpp -o $@
$(OUT)/TTWVRWebcamWalk.dll: Plugin.cpp Axis.h StuckStick.h VirtualPad.h Trip.h PhysicalGait.h PhysicalJump.h OriginalWalking.h OriginalSettings.h NativeSprint.h NativeStealth.h PaceStealth.h RackLayer.cpp RackGeometry.h RackCorner.h RackFootprint.h RackTopBar.h
	mkdir -p $(OUT)
	$(CXXWIN) $(FLAGS) -I$(OPENXR_HEADERS) -Wno-missing-field-initializers -static -shared -s -Wl,--kill-at Plugin.cpp RackLayer.cpp -lws2_32 -lgdi32 -o $@
test: tests.cpp PaceStealth.h StuckStick.h PhysicalJump.h Axis.h Trip.h PhysicalGait.h TestLane.h OriginalWalking.h PhysicalChecks.cpp
	mkdir -p $(OUT)
	$(CXX) $(FLAGS) tests.cpp -o $(OUT)/test-axis
	$(OUT)/test-axis
	$(CXX) $(FLAGS) PhysicalChecks.cpp -o $(OUT)/test-physical
	$(OUT)/test-physical

$(OUT)/test-rack.exe: RackTest.cpp RackGeometry.h
	mkdir -p $(OUT)
	$(CXXWIN) $(FLAGS) -I$(OPENXR_HEADERS) -Wno-missing-field-initializers -static RackTest.cpp -ld3d11 -ld3dcompiler_47 -lws2_32 -o $@
rack-test: $(OUT)/test-rack.exe

# The standalone lab uses the active Windows runtime and runs outside Fallout.
$(OUT)/test-openxr.a: test-openxr.def
	mkdir -p $(OUT)
	x86_64-w64-mingw32-dlltool -d $< -l $@
$(OUT)/PhysicalWalkingTest.exe: PhysicalTest.cpp PhysicalPanel.h PhysicalGait.h OriginalWalking.h OriginalSettings.h TestLane.h Axis.h $(OUT)/test-openxr.a
	x86_64-w64-mingw32-g++ $(FLAGS) -I$(OPENXR_HEADERS) -Wno-missing-field-initializers -static -s PhysicalTest.cpp $(OUT)/test-openxr.a -ld3d11 -ldxgi -lws2_32 -lgdi32 -luuid -o $@
physical-test: $(OUT)/PhysicalWalkingTest.exe

.PHONY: release
release: $(OUT)/TTWVRWebcamWalk.dll TTWVRPhysicalWalking.ini package_release.py ../LICENSE
	python3 package_release.py $(OUT)
