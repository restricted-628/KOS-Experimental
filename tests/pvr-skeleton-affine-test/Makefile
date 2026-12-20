# KallistiOS ##version##
# Copyright (C) 2026 Joseph Black
CC ?= cc
CFLAGS ?= -O2
include ../Makefile.host-test
CPPFLAGS += -I../../utils/host/chunk/include -I../../kernel/arch/dreamcast/include
TARGET = pvr-skeleton-affine-test
PVR = ../../addons/libPVR/src
SOURCES = test.c $(PVR)/pvr_chunk_skeleton_affine.c \
          $(PVR)/pvr_chunk_skeleton_asset.c $(PVR)/pvr_lighting.c \
          $(PVR)/pvr_deform.c $(PVR)/pvr_chunk_hierarchy.c \
          ../../addons/libPVR/src/animation.c \
          ../../addons/libPVR/src/matrix_compose.c \
          ../../addons/libPVR/src/matrix_camera.c
HEADERS = ../../addons/include/dc/pvr_chunk_skeleton_affine.h \
          ../../addons/include/dc/pvr_skin_prepared.h \
          $(PVR)/pvr_skin_internal.h compact-fixtures.h
.PHONY: all test clean dreamcast
all: $(TARGET)
$(TARGET): $(SOURCES) $(HEADERS)
	$(CC) $(CFLAGS) $(CPPFLAGS) $(SOURCES) $(LDLIBS) -o $@
test: $(TARGET)
	./$(TARGET)
dreamcast: $(TARGET).elf
$(TARGET).elf: test.c $(HEADERS) $(KOS_BASE)/lib/$(KOS_ARCH)/libkallisti.a $(KOS_BASE)/addons/lib/$(KOS_ARCH)/libPVR.a
	kos-cc -Wall -Wextra -Werror $< -lm -o $@
clean:
	$(RM) $(TARGET) $(TARGET).elf
include ../../utils/Makefile.sh4zam-state
