CXX32 ?= i686-w64-mingw32-g++
TTW_DATA ?= ../local/lockpick-lab/instance/mods/Tale of Two Wastelands
ASSET_PYTHON ?= ../local/lockpick-dev/asset-env/bin/python
TEMPLATE ?= ../local/lockpick-dev/revisions/visuals/assets/tincan01.nif
BLENDER ?= blender
DATA = build/Data
MESHES = $(addprefix $(DATA)/meshes/FieldLights/,$(addsuffix .nif,Torch Flare Burning Spent FlareFire HandLTorch HandRTorch HandLFlare HandRFlare HandLCap HandRCap))
DLL = $(DATA)/NVSE/Plugins/TTWVRFieldLights.dll
.PHONY: all art package test
all: $(DLL) $(DATA)/TTWVRFieldLights.esp $(DATA)/TTWVRFieldLightsInteriors.esp $(DATA)/sound/fx/FieldLights/hiss.wav $(MESHES)
$(DLL): $(wildcard src/*.cpp src/*.h src/*.inc) Makefile ../../shared/ControllerPoll.h
	mkdir -p $(dir $@)
	$(CXX32) -std=c++17 -O2 -Wall -Wextra -Werror -static -shared -s src/*.cpp -o $@
$(DATA)/TTWVRFieldLights.esp $(DATA)/TTWVRFieldLightsInteriors.esp &: tools/records.py tools/flare_lists.py
	python3 tools/records.py "$(TTW_DATA)" "$(DATA)"
$(DATA)/sound/fx/FieldLights/hiss.wav: tools/audio.py
	python3 tools/audio.py
art: $(MESHES)
build/art/Torch.json build/art/Flare.json build/art/Torch.png build/art/Flare.png &: tools/export_blender.py art/field-lights.blend
	$(BLENDER) -b art/field-lights.blend -P tools/export_blender.py
$(MESHES) &: tools/mesh.py tools/effects.py build/art/Torch.json build/art/Flare.json build/art/Torch.png build/art/Flare.png
	"$(ASSET_PYTHON)" tools/mesh.py "$(TEMPLATE)"
test: all
	$(ASSET_PYTHON) tests/verify.py
package: test
	python3 tools/package.py
