# KallistiOS ##version##
#
# Host-side Chunk model resource-binding tests.
# Copyright (C) 2026 Joseph Black

CC ?= cc
CFLAGS ?= -O2
include ../Makefile.host-test
CPPFLAGS += -Iinclude -I../pvr-chunk-render-test/include \
            -I../../kernel/arch/dreamcast/include

TARGET = pvr-chunk-binding-test
SOURCES = pvr-chunk-binding-test.c \
          ../../addons/libPVR/src/pvr_chunk_binding.c \
          ../../addons/libPVR/src/pvr_chunk_layer_asset.c \
          ../../addons/libPVR/src/pvr_chunk_layer_binding.c \
          ../../addons/libPVR/src/pvr_material_recipe.c \
          ../../addons/libPVR/src/pvr_chunk_route.c \
          ../../addons/libPVR/src/pvr_lighting.c
LDLIBS += -lm
HEADERS = ../../addons/include/dc/pvr_chunk_binding.h \
          ../../addons/include/dc/pvr_chunk_layer.h \
          ../../addons/include/dc/pvr_material_types.h \
          ../../addons/include/dc/pvr_chunk_layer_asset.h \
          ../../addons/libPVR/src/pvr_chunk_layer_internal.h

.PHONY: all clean test

all: $(TARGET)

$(TARGET): $(SOURCES) $(HEADERS)
	$(CC) $(CFLAGS) $(CPPFLAGS) $(SOURCES) $(LDLIBS) -o $@

test: $(TARGET)
	./$(TARGET)

clean:
	rm -rf $(TARGET) $(TARGET).dSYM
