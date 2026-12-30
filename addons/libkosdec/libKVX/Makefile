# Explicit opt-in. No change to ordinary KOSdec builds.
BUILD ?= .build/native
HOST_CC ?= cc
HOST_FLAGS ?= -O3
PREFIX ?= $(KOS_BASE)/addons
ifndef HOST_LZ4
LZ4_HOST_LIB = ../../libLZ4/upstream/lib
include ../../../utils/Makefile.host-lz4
HOST_LZ4 = $(BUILD)/lz4.o $(BUILD)/lz4hc.o
HOST_DEPS = $(HOST_LZ4)
$(HOST_DEPS): $(BUILD)/%.o: $(LZ4_HOST_LIB)/%.c $(LZ4_HOST_HEADERS) Makefile
	@mkdir -p $(@D)
	$(HOST_CC) $(HOST_FLAGS) $(CPPFLAGS) -c $< -o $@
endif
SH_CC ?= kos-cc
SH_AR ?= sh-elf-ar
SH_CFLAGS ?= -O2
VQDIR = ../../libVQ
BASE = -I../../include -std=gnu17 -Wall -Wextra -Werror -Iinclude -fno-fast-math -ffp-contract=off
HOST = $(HOST_CC) $(BASE) $(HOST_FLAGS) $(CPPFLAGS)
HEADERS = ../../include/kos/asset_checks.h $(wildcard src/*.h include/kosdec/*.h tools/*.h)
ARCHIVE = $(BUILD)/libKVX.a
.DEFAULT_GOAL := host
.PHONY: host test sanitize sh4 example vq
host: $(BUILD)/kvxenc $(BUILD)/kvxcheck
vq:
	$(MAKE) -C $(VQDIR) libVQ.a
$(BUILD)/kvxenc: tools/kvxenc.c $(HEADERS) Makefile vq $(HOST_DEPS)
	@mkdir -p $(@D)
	$(HOST) -I$(VQDIR) $< $(VQDIR)/libVQ.a $(HOST_LZ4) -lm -o $@
$(BUILD)/kvxcheck: tools/kvxcheck.c $(HEADERS) Makefile $(HOST_DEPS)
	@mkdir -p $(@D)
	$(HOST) $< $(HOST_LZ4) -o $@

sh4: $(ARCHIVE)
.PHONY: install
install: sh4 $(BUILD)/libKVX-banked.a
	mkdir -p $(PREFIX)/include/kosdec $(PREFIX)/lib/dreamcast
	cp include/kosdec/kvx.h $(PREFIX)/include/kosdec/
	cp $(ARCHIVE) $(BUILD)/libKVX-banked.a $(PREFIX)/lib/dreamcast/
$(BUILD)/%.o: src/%.c $(HEADERS) Makefile
	@mkdir -p $(@D)
	$(SH_CC) $(SH_CFLAGS) $(BASE) -I$(KOS_BASE)/addons/include -c $< -o $@ -MD -MP
$(ARCHIVE): $(BUILD)/player.o $(BUILD)/disc.o
	$(SH_AR) rcs $@.new $^
	mv $@.new $@
example: sh4
	$(SH_CC) $(SH_CFLAGS) $(BASE) examples/play.c $(ARCHIVE) $(KOS_BASE)/addons/lib/dreamcast/libLZ4.a -o $(BUILD)/play.elf

test: host $(BUILD)/kvxbank
	python3 tests/bank.py $(BUILD)/kvxbank
	$(HOST) tests/check.c $(HOST_LZ4) -o $(BUILD)/test
	$(BUILD)/test
	python3 tests/test.py $(BUILD)

sanitize:
	$(MAKE) test BUILD=$(BUILD)/sanitize HOST_FLAGS="-O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer"

# Banked audio variant; never mix the two player archives.
SOUND = ../../../kernel/arch/dreamcast/sound
BANK_FLAGS = -DKVX_BANKED -I$(SOUND) -I$(KOS_BASE)/addons/include
.PHONY: banked
banked: $(BUILD)/kvxbank $(BUILD)/play-banked.elf
$(BUILD)/kvxbank: tools/kvxbank.c $(HEADERS) Makefile $(HOST_DEPS)
	@mkdir -p $(@D)
	$(HOST) $< $(HOST_LZ4) -o $@
$(BUILD)/banked/%.o: src/%.c $(HEADERS) $(SOUND)/snd_gdstream_finite.h Makefile
	@mkdir -p $(@D)
	$(SH_CC) $(SH_CFLAGS) $(BASE) $(BANK_FLAGS) -MD -MP -c $< -o $@
-include $(BUILD)/player.d $(BUILD)/disc.d $(BUILD)/banked/player.d $(BUILD)/banked/disc.d
$(BUILD)/libKVX-banked.a: $(BUILD)/banked/player.o $(BUILD)/banked/disc.o
	$(SH_AR) rcs $@.new $^
	mv $@.new $@
$(BUILD)/play-banked.elf: examples/play.c $(BUILD)/libKVX-banked.a
	$(SH_CC) $(SH_CFLAGS) $(BASE) $(BANK_FLAGS) $^ $(KOS_BASE)/addons/lib/dreamcast/libLZ4.a -Wl,-Map,$@.map -o $@

# Only delete this package's outputs. BUILD can be an existing directory.
.PHONY: clean
clean:
	$(RM) $(addprefix $(BUILD)/,player.o player.d disc.o disc.d libKVX.a libKVX.a.new \
	    banked/player.o banked/player.d banked/disc.o banked/disc.d \
	    libKVX-banked.a libKVX-banked.a.new play.elf play-banked.elf play-banked.elf.map \
	    kvxenc kvxcheck kvxbank test lz4.o lz4hc.o)
