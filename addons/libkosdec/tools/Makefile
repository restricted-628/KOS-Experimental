.DEFAULT_GOAL := all
HOST_CC ?= cc
HOST_CFLAGS ?= -O2
BUILD ?= .build
SHZ_INCLUDE ?= ../../libsh4zam/upstream/include
STRICT = -std=gnu17 -Wall -Wextra -Werror -fno-fast-math -ffp-contract=off -fno-lto
SOURCES = adxcheck.c ../libADX/src/decoder.c ../libADX/src/adx_math.c ../libADX/src/adx_setup.c
HEADERS = ../libADX/include/kosdec/adx.h ../libADX/src/adx_math.h ../libADX/src/adx_filter.h ../libADX/src/adx_setup_table.h ../libADX/src/adx_rounded_setup_table.h $(SHZ_INCLUDE)/sh4zam/shz_cdefs.h
FLAGS = $(STRICT) -I../libADX/include -isystem $(SHZ_INCLUDE) -DMEDIA_ADX_MATH_HOST_TEST

.PHONY: all test sanitize clean
all: $(BUILD)/adxcheck $(BUILD)/sfdrate $(BUILD)/mp2import $(BUILD)/sanenc
STB_DIR ?= ../../../utils/pvrtex
$(BUILD)/sanenc: sanenc.c ../libSFD/include/kosdec/san.h $(STB_DIR)/stb_image.h Makefile
	mkdir -p $(@D)
	$(HOST_CC) $(HOST_CFLAGS) $(STRICT) -I../libSFD/include -isystem $(STB_DIR) $< -lm -o $@
.PHONY: sanenc-test
sanenc-test: $(BUILD)/sanenc
	python3 test_sanenc.py $(BUILD)/sanenc

MP2_SOURCES = mp2import.c ../libMP2/src/mp2.c
MP2_HEADERS = ../libMP2/include/kosdec/mp2.h ../libMP2/src/mp2_internal.h ../libMP2/src/tables.h ../layer2_internal.h
$(BUILD)/mp2import: $(MP2_SOURCES) $(MP2_HEADERS) Makefile
	mkdir -p $(@D)
	$(HOST_CC) $(HOST_CFLAGS) $(STRICT) -I../libMP2/include $(MP2_SOURCES) -lm -o $@
.PHONY: mp2import-test
mp2import-test: $(BUILD)/mp2import
	python3 test_mp2import.py $<

SFD_SOURCES = sfdrate.c ../libSFD/src/demux.c
SFD_HEADERS = ../libSFD/include/kosdec/sfd.h ../libSFD/src/demux_internal.h
$(BUILD)/sfdrate: $(SFD_SOURCES) $(SFD_HEADERS) Makefile
	mkdir -p $(@D)
	$(HOST_CC) $(HOST_CFLAGS) $(STRICT) -I../libSFD/include $(SFD_SOURCES) -o $@

$(BUILD)/adxcheck: $(SOURCES) $(HEADERS) Makefile
	mkdir -p $(@D)
	$(HOST_CC) $(HOST_CFLAGS) $(FLAGS) $(SOURCES) -lm -o $@
$(BUILD)/sanitize/adxcheck: $(SOURCES) $(HEADERS) Makefile
	mkdir -p $(@D)
	$(HOST_CC) -O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer $(FLAGS) $(SOURCES) -lm -o $@
test: $(BUILD)/adxcheck mp2import-test sanenc-test
	python3 test_adxcheck.py $(BUILD)/adxcheck
sanitize: $(BUILD)/sanitize/adxcheck
	$(MAKE) mp2import-test sanenc-test BUILD=$(BUILD)/sanitize HOST_CFLAGS='-O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer'
	python3 test_adxcheck.py $(BUILD)/sanitize/adxcheck
# Offline movie authoring is optional. Neither compiler runs on Dreamcast.
HOST_CXX ?= c++
HOST_CXXFLAGS ?= -O2
.PHONY: tm2x-tools tm2x-test tm2x-sanitize
tm2x-tools: $(BUILD)/dk4enc $(BUILD)/tm2xenc
$(BUILD)/dk4enc: dk4enc.c ../libDuck/src/quantizer.h Makefile
	mkdir -p $(@D)
	$(HOST_CC) $(HOST_CFLAGS) $(STRICT) $< -o $@
$(BUILD)/tm2xenc: tm2xenc.cpp Makefile
	mkdir -p $(@D)
	$(HOST_CXX) $(HOST_CXXFLAGS) -std=c++17 -Wall -Wextra -Werror -fno-fast-math -ffp-contract=off $< -o $@
tm2x-test: tm2x-tools
	$(MAKE) -C ../libTM2X example BUILD=$(abspath $(BUILD))/reader HOST_CC='$(HOST_CC)' HOST_CFLAGS='$(HOST_CFLAGS)'
	python3 test_tm2x.py $(BUILD)
tm2x-sanitize:
	$(MAKE) tm2x-test BUILD=$(BUILD)/sanitize \
	    HOST_CFLAGS='-O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer' \
	    HOST_CXXFLAGS='-O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer'

clean:
	rm -rf $(BUILD)

# Self-contained host directory, with FFmpeg selected separately at run time.
.PHONY: kosenc kosenc-test
KOSENC_DIR = $(abspath $(BUILD))/KOSenc
kosenc: all tm2x-tools
	$(MAKE) -C ../libAFS host BUILD="$(abspath $(BUILD))/enc-afs"
	$(MAKE) -C ../libACX host BUILD="$(abspath $(BUILD))/enc-acx"
	$(MAKE) -C ../libKVX host BUILD="$(abspath $(BUILD))/enc-kvx"
	mkdir -p "$(KOSENC_DIR)"
	cp $(BUILD)/enc-afs/host/afs $(BUILD)/enc-acx/host/acx $(BUILD)/enc-kvx/kvxenc $(BUILD)/enc-kvx/kvxcheck \
	    $(BUILD)/dk4enc $(BUILD)/tm2xenc $(BUILD)/sanenc $(BUILD)/mp2import $(BUILD)/adxcheck sfdmux.py "$(KOSENC_DIR)/"
	cp kosenc.py "$(KOSENC_DIR)/kosenc"
	chmod +x "$(KOSENC_DIR)/kosenc"
kosenc-test: kosenc
	$(MAKE) -C ../libDuck example BUILD="$(abspath $(BUILD))/enc-duck"
	$(MAKE) -C ../libTM2X example BUILD="$(abspath $(BUILD))/enc-tm2x"
	$(HOST_CC) $(HOST_CFLAGS) $(STRICT) -I../libAHX/include ../libAHX/tests/parser.c ../libAHX/src/parser.c -o "$(BUILD)/enc-ahx-parser"
	python3 -B test_kosenc.py "$(KOSENC_DIR)/kosenc"
