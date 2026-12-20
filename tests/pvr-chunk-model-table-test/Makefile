# KallistiOS ##version##
#
# Host-side Chunk model-table tests.
# Copyright (C) 2026 Joseph Black
#

CC ?= cc
CFLAGS ?= -O2
include ../Makefile.host-test
CPPFLAGS += -I../pvr-chunk-model-test/include \
	-I../../utils/pvr-model-convert \
	-I../../kernel/arch/dreamcast/include

TARGET = pvr-chunk-model-table-test
SOURCES = pvr-chunk-model-table-test.c \
	../../utils/pvr-model-convert/pvr-model-table-ir.c \
	../../addons/libPVR/src/pvr_chunk_model.c \
	../../addons/libPVR/src/pvr_chunk_asset.c \
	../../addons/libPVR/src/pvr_chunk_model_table.c

.PHONY: all clean test

all: $(TARGET)

$(TARGET): $(SOURCES)
	$(CC) $(CFLAGS) $(CPPFLAGS) $(SOURCES) -lm -o $@

test: $(TARGET)
	./$(TARGET)

clean:
	rm -f $(TARGET)
	rm -rf $(TARGET).dSYM
