# Second Reality Remastered: Future Crew's 1993 demo remastered for the original Xbox on XODK. Everything a build writes
# goes under build/; `make clean` removes it.
#
#   make                  the demo: build/SecondReality/xbox/default.xbe, with its data in xbox/data/
#   make iso              build/SecondReality/Second_Reality_Remastered.iso, for xemu or a console
#   make data             the 1993 demo's data, extracted from its sources (the port's tools/mkdata.py) into build/data/
#   make instruments      the score's new instruments, made again into assets/instruments/ (tools/make_instruments.py)
#   make soundtrack_test  the score played on the PC (tests/soundtrack_host): a WAV of it and its note starts
#   make art              the redrawn pictures from ART_DIR (set it in local.mk) into assets/art/ (README.md, "Pictures")
#   make clean            remove build/
#
# The redrawn pictures are in assets/art/, converted for the console at build time with python3's PIL.
#
# For development: AUTOSTART=1 skips the start card, START_SECONDS=N begins N seconds into the script (make clean
# between changes of these: the build follows sources, not options).
#
# Built with XODK (https://github.com/kooscode/xodk), the release named below, which the first build downloads, checks
# and unpacks into third_party/xodk_sdk (not in git); or XODK_SDK set to another SDK folder, here or in local.mk. XODK
# needs LLVM 21. The 1993 parts and their data tools come from the port, a submodule:
# git submodule update --init --recursive.

ROOT := $(realpath $(CURDIR))
BUILD := $(ROOT)/build
-include $(ROOT)/local.mk
XODK_VERSION := 0.1.10
XODK_SDK_ZIP := xodk_v$(XODK_VERSION)_linux_x86_64
XODK_SDK_URL := https://github.com/kooscode/xodk/releases/download/v$(XODK_VERSION)/$(XODK_SDK_ZIP).zip
XODK_SDK_SHA256 := ccf4204e60b5ebdf76fe2f7c7f87b2a030e2ae55fc58faa234f6cf85c4a53fee
XODK_SDK_DIR := $(ROOT)/third_party/xodk_sdk
XODK_SDK ?= $(XODK_SDK_DIR)/$(XODK_SDK_ZIP)/xodk
PORT_DIR := $(ROOT)/third_party/second_reality_port

TITLE_BUILD := $(BUILD)/SecondReality
XODK_MAKE = $(MAKE) --no-print-directory -C $(ROOT) -f $(ROOT)/xodk_title.mk BUILD=$(TITLE_BUILD) XODK_SDK=$(XODK_SDK) \
    AUTOSTART=$(AUTOSTART) START_SECONDS=$(START_SECONDS)

.PHONY: all demo iso data instruments soundtrack_test art pictures part_pictures clean check_xodk xodk_sdk
all: demo

# --- The title

demo: check_xodk data
	+@$(XODK_MAKE)
	@mkdir -p $(TITLE_BUILD)/xbox/data/instruments
	@cp -p $(BUILD)/data/* $(TITLE_BUILD)/xbox/data/
	@cp -p $(ROOT)/assets/instruments/*.wav $(TITLE_BUILD)/xbox/data/instruments/
	@$(MAKE) --no-print-directory pictures part_pictures

iso: demo
	+@$(XODK_MAKE) iso

# The 1993 data: the port's extraction script writes into the port's own build/data, copied here; --og1993 takes the
# lens face as the 1993 release shipped it, with the pentagram on its forehead (the port's third_party/FC-1993).
data: $(BUILD)/data/REALITY.FC

$(BUILD)/data/REALITY.FC: $(PORT_DIR)/tools/mkdata.py
	@test -d $(PORT_DIR)/third_party/SecondReality/MAIN || \
	    { echo "the 1993 sources are missing: git submodule update --init --recursive"; exit 1; }
	@python3 -I $(PORT_DIR)/tools/mkdata.py --og1993 >/dev/null
	@mkdir -p $(BUILD)/data
	@cp -p $(PORT_DIR)/build/data/* $(BUILD)/data/

# --- The soundtrack

# The new instruments are in git (assets/instruments/); this makes them again after a change to their synthesiser.
instruments:
	@python3 -I $(ROOT)/tools/make_instruments.py $(ROOT)/assets/instruments

# The score player and mixer built for the PC (tests/soundtrack_host): renders the whole score to
# build/soundtrack_host/score.wav (with a preview of the console's effects) and lists its note starts in notes.txt.
soundtrack_test: data
	+@$(MAKE) --no-print-directory -C $(ROOT)/tests/soundtrack_host
	@$(BUILD)/soundtrack_host/soundtrack_host --data $(BUILD)/data --instruments $(ROOT)/assets/instruments \
	    --wav $(BUILD)/soundtrack_host/score.wav --notes $(BUILD)/soundtrack_host/notes.txt --benchmark

# --- The pictures

# The redrawn pictures are assets/art/NN_name.png, .jpg or .jpeg (the 1993 ones assets/art/1993/NN.png, made by
# tools/original_pictures.py). `make art` copies new ones in from ART_DIR (set it in local.mk to your folder).
art:
	@test -n "$(ART_DIR)" || { echo "art: set ART_DIR to the folder of the redrawn pictures (in local.mk)"; exit 1; }
	@mkdir -p $(ROOT)/assets/art
	@for file in "$(ART_DIR)"/[0-9][0-9]_*; do \
	    case "$$file" in \
	        *.png|*.PNG|*.jpg|*.JPG|*.jpeg|*.JPEG) cp -p "$$file" $(ROOT)/assets/art/ && echo "art: $$(basename "$$file")" ;; \
	    esac; \
	done

# Every picture resized for the console into build/art (tools/prepare_pictures.py, which skips those already done), then
# into the title's data/art/, for render::LoadPicture.
pictures: $(BUILD)/tools/compress_texture
	@python3 -I $(ROOT)/tools/prepare_pictures.py $(BUILD)/art $(BUILD)/tools/compress_texture
	@rm -rf $(TITLE_BUILD)/xbox/data/art
	@cp -rp $(BUILD)/art $(TITLE_BUILD)/xbox/data/art

# The pictures' DXT compressor, for the PC (tools/compress_texture.cpp, with stb_dxt).
$(BUILD)/tools/compress_texture: $(ROOT)/tools/compress_texture.cpp $(ROOT)/third_party/stb/stb_dxt.h
	@mkdir -p $(@D)
	@$(CXX) -std=c++23 -O2 -Wall -Wextra -Werror -o $@ $<

# The pictures a few parts read in a form of their own, into the title's data folder: the troll (TECHNO, picture 04),
# the jelly picture (JPLOGO, 09), the sword (RAYSCRL, 08, tools/closing_art.py) and the credits' shots (below).
ART := $(ROOT)/assets/art
TROLL_ART := $(firstword $(wildcard $(ART)/04_*.jpeg $(ART)/04_*.jpg $(ART)/04_*.png))
JELLY_ART := $(firstword $(wildcard $(ART)/09_*.jpeg $(ART)/09_*.jpg $(ART)/09_*.png))
PART_PICTURES := $(BUILD)/part_pictures
CREDIT_SHOTS := $(wildcard $(ROOT)/assets/credits/[0-9][0-9].jpg)
part_pictures: $(if $(TROLL_ART),$(PART_PICTURES)/TROLL_FRONT.RGBA) $(if $(JELLY_ART),$(PART_PICTURES)/JP_FRONT.RGBA) \
        $(PART_PICTURES)/SWORD.RGBA \
        $(patsubst $(ROOT)/assets/credits/%.jpg,$(PART_PICTURES)/CRED_%.JPG,$(CREDIT_SHOTS))
	@cp -p $(PART_PICTURES)/* $(TITLE_BUILD)/xbox/data/

# The troll's depth layers (tools/troll_layers.py writes TROLL_BACK, TROLL_FRONT, TROLL_RIM and TROLL_SHINE together).
$(PART_PICTURES)/TROLL_FRONT.RGBA: $(TROLL_ART) $(ROOT)/tools/troll_layers.py
	@mkdir -p $(@D)
	@python3 -I $(ROOT)/tools/troll_layers.py "$<" $(PART_PICTURES)

# The jelly picture's depth layers (tools/jelly_layers.py writes JP_BACK, JP_FRONT, JP_LIGHTS, JP_WIND and JP_BACKDROP
# together).
$(PART_PICTURES)/JP_FRONT.RGBA: $(JELLY_ART) $(ROOT)/tools/jelly_layers.py
	@mkdir -p $(@D)
	@python3 -I $(ROOT)/tools/jelly_layers.py "$<" $(PART_PICTURES)

# CRED's cards: a shot of each remastered part (assets/credits/NN.jpg, NN the 1993 credits picture it replaces), 512 x 256.
$(PART_PICTURES)/CRED_%.JPG: $(ROOT)/assets/credits/%.jpg
	@mkdir -p $(@D)
	@python3 -I -c "import sys; from PIL import Image; \
	    Image.open(sys.argv[1]).convert('RGB').resize((512, 256), Image.LANCZOS).save(sys.argv[2], quality=92)" "$<" "$@"

# The sword (tools/closing_art.py writes SWORD.RGBA, its solid SWORD.MESH and its normals SWORD_NORMALS.RGBA together).
$(PART_PICTURES)/SWORD.RGBA: $(ROOT)/tools/closing_art.py $(wildcard $(ART)/08_*)
	@mkdir -p $(@D)
	@python3 -I $(ROOT)/tools/closing_art.py "$(ART)" $(PART_PICTURES)

# --- XODK

# XODK is fetched on the first build when the default SDK folder is empty; an XODK_SDK of your own must already be there.
check_xodk:
	@test -f "$(XODK_SDK)/xodk.mk" || case "$(XODK_SDK)" in \
	    "$(XODK_SDK_DIR)"/*) $(MAKE) --no-print-directory xodk_sdk ;; \
	    *) echo "XODK is missing: XODK_SDK ($(XODK_SDK)) has no xodk.mk"; exit 1 ;; \
	    esac

# The XODK release the demo is built with, into third_party/xodk_sdk: XODK_ZIP=FILE takes a zip you have, else it is
# downloaded. Its SHA-256 is checked: a zip that does not match is deleted and the build stops.
XODK_SDK_FILE := $(XODK_SDK_DIR)/$(XODK_SDK_ZIP).zip
xodk_sdk:
	@mkdir -p $(XODK_SDK_DIR)
	@if [ -n "$(XODK_ZIP)" ]; then cp "$(XODK_ZIP)" "$(XODK_SDK_FILE)"; \
	elif [ ! -f "$(XODK_SDK_FILE)" ]; then \
	    echo "XODK $(XODK_VERSION): downloading $(XODK_SDK_URL)"; \
	    curl -fsSL --connect-timeout 20 --max-time 600 -o "$(XODK_SDK_FILE).part" "$(XODK_SDK_URL)" \
	        && mv "$(XODK_SDK_FILE).part" "$(XODK_SDK_FILE)" \
	    || { rm -f "$(XODK_SDK_FILE).part"; echo "XODK $(XODK_VERSION): could not download it; run make XODK_ZIP=FILE"; exit 1; }; \
	fi
	@echo "$(XODK_SDK_SHA256)  $(XODK_SDK_FILE)" | sha256sum -c --quiet - || \
	    { rm -f "$(XODK_SDK_FILE)"; echo "XODK $(XODK_VERSION): the zip's SHA-256 does not match; deleted it"; exit 1; }
	@rm -rf "$(XODK_SDK_DIR)/$(XODK_SDK_ZIP)"
	@cd $(XODK_SDK_DIR) && unzip -q $(XODK_SDK_ZIP).zip
	@echo "XODK $(XODK_VERSION) is in $(XODK_SDK)"

clean:
	rm -rf $(BUILD)
