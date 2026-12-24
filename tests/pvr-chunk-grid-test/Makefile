# KallistiOS ##version##
# Copyright (C) 2026 Joseph Black
CC ?= cc
CFLAGS ?= -O2
PYTHON ?= python3
include ../Makefile.host-test
CPPFLAGS += -DGRID_HOST -I../../utils/host/chunk/include -I../../kernel/arch/dreamcast/include
LDLIBS += -lm
TARGET = pvr-chunk-grid-test
EXAMPLE = ../../examples/dreamcast/pvr/chunk_grid
PVR = ../../addons/libPVR/src
CONVERTER = ../../utils/pvr-model-convert/pvr-model-convert
SOURCES = $(EXAMPLE)/chunk-grid.c ../pvr-chunk-scene-integration-test/host-support.c \
          $(PVR)/pvr_chunk_asset.c $(PVR)/pvr_chunk_model_table.c $(PVR)/pvr_chunk_model.c \
          $(PVR)/pvr_chunk_render.c $(PVR)/pvr_geometry.c $(PVR)/pvr_frustum.c

.PHONY: all test clean
all: $(TARGET)

$(TARGET): $(SOURCES)
	$(CC) $(CFLAGS) $(CPPFLAGS) $(SOURCES) $(LDLIBS) -o $@

$(CONVERTER): $(CONVERTER).c ../../addons/include/dc/pvr_chunk_model_table.h
	$(MAKE) -C ../../utils/pvr-model-convert

grid.obj: $(EXAMPLE)/generate-grid.py
	$(PYTHON) $< $@

grid.chk: grid.obj $(CONVERTER)
	$(CONVERTER) --emit-asset $< $@

test: $(TARGET) grid.chk
	$(PYTHON) test.py ./$(TARGET) grid.chk

clean:
	rm -f $(TARGET) grid.obj grid.chk

include ../../utils/Makefile.sh4zam-state
