# KallistiOS ##version##
# Copyright (C) 2026 Joseph Black

TARGET = chunk-scene.elf
MODEL_CONVERTER = $(KOS_BASE)/utils/pvr-model-convert/pvr-model-convert
BIN2C = $(KOS_BASE)/utils/bin2c/bin2c
HOST_CC ?= cc
PYTHON ?= python3
OBJS = chunk-scene.o chunk-scene-asset.o

.PHONY: all clean run dist
all: $(TARGET) chunk-workload.elf chunk-skin-grid.elf chunk-skin-clip.elf chunk-skin-compact.elf

include $(KOS_BASE)/Makefile.rules

$(MODEL_CONVERTER): $(MODEL_CONVERTER).c $(KOS_BASE)/addons/include/dc/pvr_chunk_model_table.h
	$(MAKE) -C $(KOS_BASE)/utils/pvr-model-convert CC="$(HOST_CC)"

$(BIN2C):
	$(MAKE) -C $(KOS_BASE)/utils/bin2c

chunk-scene.chk: chunk-scene.gltf $(MODEL_CONVERTER)
	$(MODEL_CONVERTER) --emit-asset --cooked-cache $< $@

chunk-scene-asset.c: chunk-scene.chk $(BIN2C)
	$(BIN2C) $< $@ chunk_scene_asset

chunk-scene-asset.o: chunk-scene-asset.c

skin-grid.gltf: chunk-scene.gltf generate-skin-grid.py
	$(PYTHON) generate-skin-grid.py $< $@

skin-grid.chk: skin-grid.gltf $(MODEL_CONVERTER)
	$(MODEL_CONVERTER) --emit-asset --cooked-cache --join-strips --texture-id 7 $< $@

skin-grid-asset.c: skin-grid.chk $(BIN2C)
	$(BIN2C) $< $@ skin_grid_asset

# Opt-in interactive showcase; the original fixtures and goldens stay separate.
animated-showcase.gltf: skin-grid.gltf generate-showcase.py
	$(PYTHON) generate-showcase.py $< $@

animated-showcase.chk: animated-showcase.gltf $(MODEL_CONVERTER)
	$(MODEL_CONVERTER) --emit-asset --cooked-cache --join-strips --texture-id 7 $< $@

animated-showcase-asset.c: animated-showcase.chk $(BIN2C)
	$(BIN2C) $< $@ animated_showcase_asset

animated-showcase.o: chunk-scene.c animated-showcase.h ../showcase_common.h
	kos-cc $(CFLAGS) $(CPPFLAGS) -std=gnu23 -Wall -Wextra -Werror -DCHUNK_SCENE_GRID -DCHUNK_SCENE_SHOWCASE -c $< -o $@

animated-showcase-smoke.o: chunk-scene.c animated-showcase.h ../showcase_common.h
	kos-cc $(CFLAGS) $(CPPFLAGS) -std=gnu23 -Wall -Wextra -Werror -DCHUNK_SCENE_GRID -DCHUNK_SCENE_SHOWCASE -DCHUNK_SCENE_SHOWCASE_SMOKE -c $< -o $@

animated-showcase.elf: animated-showcase.o animated-showcase-asset.o $(KOS_BASE)/lib/$(KOS_ARCH)/libkallisti.a $(KOS_BASE)/addons/lib/$(KOS_ARCH)/libPVR.a
	kos-cc -o $@ animated-showcase.o animated-showcase-asset.o

animated-showcase-smoke.elf: animated-showcase-smoke.o animated-showcase-asset.o $(KOS_BASE)/lib/$(KOS_ARCH)/libkallisti.a $(KOS_BASE)/addons/lib/$(KOS_ARCH)/libPVR.a
	kos-cc -o $@ animated-showcase-smoke.o animated-showcase-asset.o

chunk-skin-grid.o: chunk-scene.c grid-goldens.h
	kos-cc $(CFLAGS) $(CPPFLAGS) -DCHUNK_SCENE_GRID -c $< -o $@

chunk-skin-grid.elf: chunk-skin-grid.o skin-grid-asset.o $(KOS_BASE)/lib/$(KOS_ARCH)/libkallisti.a $(KOS_BASE)/addons/lib/$(KOS_ARCH)/libPVR.a
	kos-cc -o $@ chunk-skin-grid.o skin-grid-asset.o

chunk-skin-clip.o: chunk-scene.c grid-goldens.h grid-clipping.h
	kos-cc $(CFLAGS) $(CPPFLAGS) -DCHUNK_SCENE_GRID -DCHUNK_SCENE_CLIP -c $< -o $@

chunk-skin-clip.elf: chunk-skin-clip.o skin-grid-asset.o $(KOS_BASE)/lib/$(KOS_ARCH)/libkallisti.a $(KOS_BASE)/addons/lib/$(KOS_ARCH)/libPVR.a
	kos-cc -o $@ chunk-skin-clip.o skin-grid-asset.o

chunk-skin-compact.o: chunk-scene.c grid-goldens.h grid-clipping.h
	kos-cc $(CFLAGS) $(CPPFLAGS) -DCHUNK_SCENE_GRID -DCHUNK_SCENE_CLIP -DCHUNK_SCENE_COMPACT_PALETTE -c $< -o $@

chunk-skin-compact.elf: chunk-skin-compact.o skin-grid-asset.o $(KOS_BASE)/lib/$(KOS_ARCH)/libkallisti.a $(KOS_BASE)/addons/lib/$(KOS_ARCH)/libPVR.a
	kos-cc -o $@ chunk-skin-compact.o skin-grid-asset.o

chunk-scene.o: scene-workload.h

chunk-workload.o: chunk-scene.c scene-workload.h
	kos-cc $(CFLAGS) $(CPPFLAGS) -DCHUNK_SCENE_WORKLOAD -c $< -o $@

chunk-workload.elf: chunk-workload.o chunk-scene-asset.o $(KOS_BASE)/lib/$(KOS_ARCH)/libkallisti.a $(KOS_BASE)/addons/lib/$(KOS_ARCH)/libPVR.a
	kos-cc -o $@ chunk-workload.o chunk-scene-asset.o

# Opt-in scalar baseline for the same scene, counts and timing windows.
chunk-workload-unprepared.o: chunk-scene.c scene-workload.h
	kos-cc $(CFLAGS) $(CPPFLAGS) -DCHUNK_SCENE_WORKLOAD -DCHUNK_SCENE_UNPREPARED_LIGHTING -c $< -o $@

chunk-workload-unprepared.elf: chunk-workload-unprepared.o chunk-scene-asset.o $(KOS_BASE)/lib/$(KOS_ARCH)/libkallisti.a $(KOS_BASE)/addons/lib/$(KOS_ARCH)/libPVR.a
	kos-cc -o $@ chunk-workload-unprepared.o chunk-scene-asset.o

$(TARGET): $(OBJS) $(KOS_BASE)/lib/$(KOS_ARCH)/libkallisti.a $(KOS_BASE)/addons/lib/$(KOS_ARCH)/libPVR.a
	kos-cc -o $@ $(OBJS)

# All variants allocate the decoded MODL record in chunk-scene.c.
chunk-scene.o chunk-workload.o chunk-workload-unprepared.o \
chunk-skin-grid.o chunk-skin-clip.o chunk-skin-compact.o \
animated-showcase.o animated-showcase-smoke.o: $(KOS_BASE)/addons/include/dc/pvr_chunk_model_table.h

run: $(TARGET)
	$(KOS_LOADER) $(TARGET)

clean:
	-rm -f chunk-workload-unprepared.o chunk-workload-unprepared.elf
	-rm -f animated-showcase.elf animated-showcase-smoke.elf animated-showcase.o animated-showcase-smoke.o animated-showcase-asset.o animated-showcase-asset.c animated-showcase.chk animated-showcase.gltf
	-rm -f chunk-skin-compact.elf chunk-skin-compact.o
	-rm -f chunk-skin-clip.elf chunk-skin-clip.o
	-rm -f chunk-skin-grid.elf chunk-skin-grid.o skin-grid-asset.o skin-grid-asset.c skin-grid.chk skin-grid.gltf
	-rm -f $(TARGET) $(OBJS) chunk-workload.elf chunk-workload.o chunk-scene.chk chunk-scene-asset.c

dist: all
	-rm -f chunk-skin-compact.o
	-rm -f chunk-skin-clip.o
	-rm -f chunk-skin-grid.o skin-grid-asset.o skin-grid-asset.c skin-grid.chk skin-grid.gltf
	-rm -f $(OBJS) chunk-workload.o chunk-scene.chk chunk-scene-asset.c
	$(KOS_STRIP) $(TARGET) chunk-workload.elf chunk-skin-grid.elf chunk-skin-clip.elf chunk-skin-compact.elf
