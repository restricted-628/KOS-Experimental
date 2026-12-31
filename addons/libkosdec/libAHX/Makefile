.DEFAULT_GOAL := sh4
SH_CC ?= kos-cc
SH_AR ?= sh-elf-ar
HOST_CC ?= cc
SH_CFLAGS ?= -O2
HOST_CFLAGS ?= -O2
BUILD ?= .build
PREFIX ?= $(KOS_BASE)/addons
SHZ_ROOT ?= ../../libsh4zam/upstream
AHX_SYNTH ?= fipr

ifeq ($(AHX_SYNTH),fmac)
SYNTH_FLAGS = -DKOSDEC_AHX_FMAC
else ifneq ($(AHX_SYNTH),fipr)
$(error AHX_SYNTH must be fipr or fmac)
else
SYNTH_INCLUDES = -isystem $(SHZ_ROOT)/include
endif

WARNINGS = -std=gnu17 -Wall -Wextra -Werror -Iinclude
FP_FLAGS = -fno-fast-math -ffp-contract=off -frounding-math -fno-lto
PUBLIC_HEADERS = include/kosdec/ahx.h include/kosdec/ahx_stream.h include/kosdec/ahx_player.h
HEADERS = $(PUBLIC_HEADERS) src/frame.h src/tables.h ../layer2_internal.h
SOURCES = src/parser.c src/decoder.c src/stream.c
MODE_BUILD = $(BUILD)/$(AHX_SYNTH)
SH_OBJECTS = $(patsubst src/%.c,$(MODE_BUILD)/sh4/%.o,$(SOURCES))

.PHONY: sh4 install test sanitize clean
sh4: $(MODE_BUILD)/sh4/libAHX.a

# decode_granule installs the required FPSCR once for all SH4ZAM dots.
$(MODE_BUILD)/sh4/decoder.o: private SH_CFLAGS += -DNDEBUG
$(MODE_BUILD)/sh4/%.o: src/%.c $(HEADERS) Makefile
	@mkdir -p $(@D)
	$(SH_CC) $(SH_CFLAGS) $(WARNINGS) $(FP_FLAGS) $(SYNTH_INCLUDES) $(SYNTH_FLAGS) -MD -MP -c $< -o $@

$(MODE_BUILD)/sh4/libAHX.a: $(SH_OBJECTS)
	$(SH_AR) rcs $@ $^

install: sh4
	mkdir -p $(PREFIX)/include/kosdec $(PREFIX)/lib/dreamcast
	cp $(PUBLIC_HEADERS) $(PREFIX)/include/kosdec/
	cp $(MODE_BUILD)/sh4/libAHX.a $(PREFIX)/lib/dreamcast/

$(MODE_BUILD)/host/%: tests/%.c tests/silent.h $(SOURCES) $(HEADERS) Makefile
	@mkdir -p $(@D)
	$(HOST_CC) $(HOST_CFLAGS) $(WARNINGS) $(FP_FLAGS) $(SYNTH_FLAGS) $< $(SOURCES) -lm -o $@

test: $(MODE_BUILD)/host/parser $(MODE_BUILD)/host/decoder $(MODE_BUILD)/host/stream
	$(MODE_BUILD)/host/parser
	$(MODE_BUILD)/host/decoder
	$(MODE_BUILD)/host/stream

sanitize:
	$(MAKE) test BUILD=$(BUILD)/sanitize AHX_SYNTH=$(AHX_SYNTH) HOST_CC='$(HOST_CC)' \
	    HOST_CFLAGS='-O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer'

clean:
	rm -rf $(BUILD)

-include $(SH_OBJECTS:.o=.d)

# Cross-library playback is opt-in. Standalone AHX has no sound dependency.
ADX_ROOT ?= ../libADX
ADX_BUILD = $(abspath $(MODE_BUILD))/player-adx
.PHONY: player-test
player-test:
	$(MAKE) -C $(ADX_ROOT) BUILD="$(ADX_BUILD)" HOST_CC="$(HOST_CC)" HOST_CFLAGS="$(HOST_CFLAGS)" "$(ADX_BUILD)/host-test/libADX-test.a"
	$(HOST_CC) $(HOST_CFLAGS) $(WARNINGS) $(FP_FLAGS) $(SYNTH_FLAGS) -pthread \
	    -I$(ADX_ROOT)/include -I$(ADX_ROOT)/tests/player_include -I$(ADX_ROOT)/tests \
	    tests/player.c $(SOURCES) $(ADX_ROOT)/tests/player_mock.c $(ADX_ROOT)/src/player.c \
	    $(ADX_ROOT)/src/group.c "$(ADX_BUILD)/host-test/libADX-test.a" -lm -o $(MODE_BUILD)/player-test
	$(MODE_BUILD)/player-test
