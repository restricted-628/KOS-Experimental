# KallistiOS ##version##
#
# utils/pvr-cell-convert/Makefile
# Copyright (C) 2026 Joseph Black
#

CC ?= cc
CFLAGS ?= -O2
include ../Makefile.host-test
CPPFLAGS += -I../pvr-geometry-test/include \
            -I../../kernel/arch/dreamcast/include \
            -I../pvrtex
LDLIBS += -lm

TARGET = pvr-cell-convert
SOURCES = pvr-cell-convert.c \
          ../../addons/libPVR/src/pvr_cell.c \
          ../../addons/libPVR/src/pvr_cell_asset.c \
          ../../addons/libPVR/src/pvr_sprite_geometry.c \
          ../../addons/libPVR/src/pvr_geometry.c \
          ../pvrtex/stb_image_impl.c

.PHONY: all clean install test

all: $(TARGET)

$(TARGET): ../../addons/libPVR/src/pvr_billboard_internal.h \
           ../../addons/libPVR/src/pvr_2d_rotation.h
$(TARGET): $(SOURCES)
	$(CC) $(CFLAGS) $(CPPFLAGS) $(SOURCES) $(LDLIBS) -o $@

test: $(TARGET)
	./test.py ./$(TARGET)

install: $(TARGET)
	install -m 755 $(TARGET) $(DC_TOOLS_BASE)/

clean:
	rm -f $(TARGET)
	rm -rf $(TARGET).dSYM

include ../Makefile.sh4zam-state
