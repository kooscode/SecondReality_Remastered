# Builds the demo as an XODK title. The top-level Makefile runs it from the repository (make -f xodk_title.mk) with
# BUILD set to the title's folder under build/. Everything else comes from XODK's xodk.mk.
#
# Set by the caller:
#   XODK_SDK   the SDK as it ships (the folder that holds xodk.mk)
#   BUILD      the title's build folder
#   AUTOSTART, START_SECONDS   development options (below)

XODK_TITLE := Second Reality Remastered
XODK_TITLE_ID := SR-001
XODK_SOURCES := $(sort $(wildcard src/*.cpp src/*/*.cpp))
XODK_CXXFLAGS_EXTRA := -Isrc -Ithird_party
# For development: AUTOSTART=1 skips the start card, START_SECONDS=N begins N seconds into the script.
XODK_CXXFLAGS_EXTRA += $(if $(filter 1,$(AUTOSTART)),-DSR_AUTOSTART) $(if $(START_SECONDS),-DSR_START_SECONDS=$(START_SECONDS))
XODK_THREAD_STACK_SIZE := 262144

include $(XODK_SDK)/xodk.mk
