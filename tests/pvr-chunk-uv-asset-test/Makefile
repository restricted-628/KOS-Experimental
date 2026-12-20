# KallistiOS ##version##
# Copyright (C) 2026 Joseph Black
CC ?= cc
CFLAGS ?= -O2
include ../Makefile.host-test
CPPFLAGS += -I../../utils/host/chunk/include \
            -I../../utils/pvr-model-convert \
            -I../../kernel/arch/dreamcast/include
TARGET = pvr-chunk-uv-asset-test
SOURCES = pvr-chunk-uv-asset-test.c \
          ../../utils/pvr-model-convert/pvr-uv-ir.c \
          ../../utils/pvr-model-convert/pvr-reference-ir.c \
          ../../addons/libPVR/src/pvr_chunk_uv_asset.c \
          ../../addons/libPVR/src/pvr_chunk_layer_asset.c \
          ../../addons/libPVR/src/pvr_chunk_model.c \
          ../../addons/libPVR/src/pvr_chunk_render.c \
          ../../addons/libPVR/src/pvr_geometry.c \
          ../../addons/libPVR/src/pvr_frustum.c
HEADERS = ../../addons/include/dc/pvr_chunk_uv_asset.h \
          ../../utils/pvr-model-convert/pvr-uv-ir.h \
          ../../utils/pvr-model-convert/pvr-reference-ir.h
.PHONY: all test clean dreamcast
all: $(TARGET)
$(TARGET): $(SOURCES) $(HEADERS)
	$(CC) $(CFLAGS) $(CPPFLAGS) $(SOURCES) $(LDLIBS) -o $@
test: $(TARGET)
	./$(TARGET)
dreamcast: pvr-chunk-uv-asset-test.elf
pvr-chunk-uv-asset-test.elf: pvr-chunk-uv-asset-test.c \
                            ../../utils/pvr-model-convert/pvr-uv-ir.c \
                            ../../utils/pvr-model-convert/pvr-reference-ir.c \
                            $(HEADERS) $(KOS_BASE)/lib/$(KOS_ARCH)/libkallisti.a $(KOS_BASE)/addons/lib/$(KOS_ARCH)/libPVR.a
	kos-cc $(KOS_CSTD) -Wall -Wextra -Werror -I../../utils/pvr-model-convert \
		$< ../../utils/pvr-model-convert/pvr-uv-ir.c \
		../../utils/pvr-model-convert/pvr-reference-ir.c -lm -o $@
clean:
	$(RM) $(TARGET) pvr-chunk-uv-asset-test.elf

include ../../utils/Makefile.sh4zam-state
