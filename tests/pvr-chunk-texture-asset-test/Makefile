# KallistiOS ##version##
#
# Host-side compact texture-section tests.
# Copyright (C) 2026 Joseph Black

CC ?= cc
CFLAGS ?= -O2
include ../Makefile.host-test
CPPFLAGS += -Iinclude -I../../kernel/arch/dreamcast/include

TARGET = pvr-chunk-texture-asset-test
SOURCES = pvr-chunk-texture-asset-test.c \
          ../../addons/libPVR/src/pvr_chunk_texture_asset.c

.PHONY: all clean test

all: $(TARGET)

$(TARGET): $(SOURCES)
	$(CC) $(CFLAGS) $(CPPFLAGS) $(SOURCES) -o $@

test: $(TARGET)
	./$(TARGET)

clean:
	rm -rf $(TARGET) $(TARGET).dSYM .build

# Opt-in integration check using the real encoders and AFS packer.
AFS = ../../addons/libkosdec/libAFS
ARCHIVE_FLAGS = -I$(AFS)/include -I.build
.PHONY: archive-fixture test-archive archive-dreamcast
archive-fixture:
	$(MAKE) -C ../../utils/pvr-model-convert
	$(MAKE) -C ../../utils/bin2c
	$(MAKE) -C ../../utils/pvrtex KOS_BASE=$(abspath ../..) pvrtex-libvq
	$(MAKE) -C $(AFS) host
	mkdir -p .build
	python3 archive-fixture.py .build/archive-data.h

test-archive: archive-fixture
	$(CC) $(CFLAGS) $(CPPFLAGS) $(ARCHIVE_FLAGS) archive-test.c \
	    $(filter-out $(TARGET).c,$(SOURCES)) $(AFS)/src/afs.c -o .build/archive-test
	.build/archive-test

archive-dreamcast: archive-fixture
	$(MAKE) -C $(AFS) sh4
	kos-cc -Wall -Wextra -Werror $(ARCHIVE_FLAGS) archive-test.c \
	    $(AFS)/.build/sh4/libAFS.a -o .build/archive-test.elf
	kos-cc -Wall -Wextra -Werror $(ARCHIVE_FLAGS) archive-direct.c \
	    $(AFS)/.build/sh4/libAFS.a -o .build/archive-direct.elf
