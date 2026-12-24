# KallistiOS ##version##
#
# Build-generated Chunk model asset example
# Copyright (C) 2026 Joseph Black

TARGET = chunk-asset.elf
MODEL_SOURCE = chunk-asset-model.obj
MODEL_ASSET = chunk-asset-model.chk
GENERATED_MODEL = chunk-asset-model.c
MODEL_CONVERTER = $(KOS_BASE)/utils/pvr-model-convert/pvr-model-convert
BIN2C = $(KOS_BASE)/utils/bin2c/bin2c
HOST_CC ?= cc
OBJS = chunk-asset.o chunk-asset-model.o

.PHONY: all clean run dist

all: $(TARGET)

include $(KOS_BASE)/Makefile.rules

clean:
	-rm -f $(TARGET) $(OBJS) $(MODEL_ASSET) $(GENERATED_MODEL)

$(MODEL_CONVERTER): $(MODEL_CONVERTER).c $(KOS_BASE)/addons/include/dc/pvr_chunk_model_table.h
	$(MAKE) -C $(KOS_BASE)/utils/pvr-model-convert CC="$(HOST_CC)"

$(BIN2C):
	$(MAKE) -C $(KOS_BASE)/utils/bin2c

$(MODEL_ASSET): $(MODEL_SOURCE) $(MODEL_CONVERTER)
	$(MODEL_CONVERTER) --join-strips --texture-id 7 --emit-asset \
		--cooked-cache \
		--scene-root --rigid-skin --morph-target 1 0 0 \
		--animation-offset 2 4 6 --lz4-vertices \
		$(MODEL_SOURCE) $@

$(GENERATED_MODEL): $(MODEL_ASSET) $(BIN2C)
	$(BIN2C) $(MODEL_ASSET) $@ chunk_asset_model

chunk-asset-model.o: $(GENERATED_MODEL)

$(TARGET): $(OBJS) $(KOS_BASE)/lib/$(KOS_ARCH)/libkallisti.a $(KOS_BASE)/addons/lib/$(KOS_ARCH)/libPVR.a \
           $(KOS_BASE)/addons/lib/$(KOS_ARCH)/libLZ4.a
	kos-cc -o $(TARGET) $(OBJS) -lLZ4

run: $(TARGET)
	$(KOS_LOADER) $(TARGET)

dist: $(TARGET)
	-rm -f $(OBJS) $(MODEL_ASSET) $(GENERATED_MODEL)
	$(KOS_STRIP) $(TARGET)
