# The soundtrack on the PC (README.md beside this): the score player and mixer of src/audio built for the host, which
# renders the remastered score to WAV files and lists its note starts, to compare with the 1993 player.
#
#   make -C tests/soundtrack_host          build/soundtrack_host/soundtrack_host
#   make -C tests/soundtrack_host clean

ROOT := $(realpath $(CURDIR)/../..)
BUILD := $(ROOT)/build/soundtrack_host
CXXFLAGS := -std=c++23 -O2 -g -Wall -Wextra -Werror -I$(ROOT)/src -MMD
SOURCES := $(ROOT)/src/audio/mixer.cpp $(ROOT)/src/audio/score.cpp $(ROOT)/src/audio/instruments.cpp \
    $(wildcard $(CURDIR)/*.cpp)
OBJECTS := $(patsubst $(ROOT)/%.cpp,$(BUILD)/%.o,$(SOURCES))

$(BUILD)/soundtrack_host: $(OBJECTS)
	$(CXX) -o $@ $^

$(BUILD)/%.o: $(ROOT)/%.cpp
	@mkdir -p $(@D)
	$(CXX) $(CXXFLAGS) -c $< -o $@

.PHONY: clean
clean:
	rm -rf $(BUILD)

-include $(OBJECTS:.o=.d)
