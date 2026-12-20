# KallistiOS ##version##
# Copyright (C) 2026 Joseph Black

CC ?= cc
CFLAGS ?= -O2
include ../Makefile.host-test
CPPFLAGS += -I../../utils/host/geometry/include \
            -I../../kernel/arch/dreamcast/include
LDLIBS += -lm
TARGET = pvr-tilemap-test
SOURCES = pvr-tilemap-test.c \
          ../../addons/libPVR/src/pvr_tilemap.c \
          ../../addons/libPVR/src/pvr_cell.c \
          ../../addons/libPVR/src/pvr_sprite_geometry.c \
          ../../addons/libPVR/src/pvr_geometry.c \
          ../../addons/libPVR/src/pvr_frustum.c
HEADERS = $(addprefix ../../addons/include/dc/, \
          pvr_tilemap.h pvr_cell.h pvr_sprite_geometry.h pvr_geometry.h \
          pvr_frustum.h) ../../kernel/arch/dreamcast/include/dc/pvr.h

.PHONY: all test clean dreamcast
all: $(TARGET)

$(TARGET): ../../addons/libPVR/src/pvr_billboard_internal.h \
           ../../addons/libPVR/src/pvr_2d_rotation.h
$(TARGET): $(SOURCES) $(HEADERS)
	$(CC) $(CFLAGS) $(CPPFLAGS) $(SOURCES) $(LDLIBS) -o $@

test: $(TARGET)
	./$(TARGET)

dreamcast: pvr-tilemap-test.elf

pvr-tilemap-test.elf: pvr-tilemap-test.c $(HEADERS) \
                     $(KOS_BASE)/lib/$(KOS_ARCH)/libkallisti.a $(KOS_BASE)/addons/lib/$(KOS_ARCH)/libPVR.a
	kos-cc $(KOS_CSTD) -Wall -Wextra $< -lm -o $@

clean:
	$(RM) $(TARGET) pvr-tilemap-test.elf

include ../../utils/Makefile.sh4zam-state
