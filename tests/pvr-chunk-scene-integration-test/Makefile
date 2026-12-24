# KallistiOS ##version##
# Copyright (C) 2026 Joseph Black

CC ?= cc
PYTHON ?= python3
CFLAGS ?= -O2
include ../Makefile.host-test
CPPFLAGS += -isystem ../../addons/include
CPPFLAGS += -DCHUNK_SCENE_HOST -include host-support.h \
            -I../../utils/host/chunk/include \
            -I../../kernel/arch/dreamcast/include
LDLIBS += -lm

TARGET = pvr-chunk-scene-integration-test
GRID_TARGET = pvr-chunk-skin-grid-test
CLIP_TARGET = pvr-chunk-skin-clip-test
COMPACT_TARGET = pvr-chunk-skin-compact-test
EXAMPLE = ../../examples/dreamcast/pvr/chunk_scene
PVR = ../../addons/libPVR/src
MATH = ../../addons/libPVR/src
SOURCES = $(EXAMPLE)/chunk-scene.c host-support.c \
          $(PVR)/pvr_chunk_asset.c $(PVR)/pvr_chunk_model.c \
          $(PVR)/pvr_chunk_model_table.c $(PVR)/pvr_chunk_scene.c \
          $(PVR)/pvr_chunk_hierarchy.c \
          $(PVR)/pvr_chunk_scene_asset.c $(PVR)/pvr_chunk_skin.c \
          $(PVR)/pvr_chunk_layer_asset.c \
          $(PVR)/pvr_chunk_uv_asset.c \
          $(PVR)/pvr_chunk_skin_asset.c $(PVR)/pvr_chunk_skeleton_asset.c \
          $(PVR)/pvr_chunk_skeleton_affine.c \
          $(PVR)/pvr_chunk_shape.c $(PVR)/pvr_chunk_shape_asset.c \
          $(PVR)/pvr_chunk_animation_asset.c \
          $(PVR)/pvr_chunk_morph_animation_asset.c \
          $(PVR)/pvr_chunk_animation_catalog.c \
          $(PVR)/pvr_chunk_cache.c $(PVR)/pvr_chunk_cache_asset.c \
          $(PVR)/pvr_chunk_render.c $(PVR)/pvr_geometry.c \
          $(PVR)/pvr_frustum.c $(PVR)/pvr_deform.c \
          $(PVR)/pvr_lighting.c $(MATH)/animation.c \
          $(MATH)/matrix_compose.c $(MATH)/matrix_camera.c

.PHONY: all test clean
all: $(TARGET) $(GRID_TARGET) $(CLIP_TARGET) $(COMPACT_TARGET)

$(TARGET): $(SOURCES) host-support.h $(EXAMPLE)/scene-workload.h
	$(CC) $(CFLAGS) $(CPPFLAGS) $(SOURCES) $(LDLIBS) -o $@

$(GRID_TARGET): $(SOURCES) host-support.h $(EXAMPLE)/grid-goldens.h
	$(CC) $(CFLAGS) $(CPPFLAGS) -DCHUNK_SCENE_GRID $(SOURCES) $(LDLIBS) -o $@

$(CLIP_TARGET): $(SOURCES) host-support.h $(EXAMPLE)/grid-goldens.h $(EXAMPLE)/grid-clipping.h
	$(CC) $(CFLAGS) $(CPPFLAGS) -DCHUNK_SCENE_GRID -DCHUNK_SCENE_CLIP $(SOURCES) $(LDLIBS) -o $@

$(COMPACT_TARGET): $(SOURCES) host-support.h $(EXAMPLE)/grid-goldens.h $(EXAMPLE)/grid-clipping.h
	$(CC) $(CFLAGS) $(CPPFLAGS) -DCHUNK_SCENE_GRID -DCHUNK_SCENE_CLIP -DCHUNK_SCENE_COMPACT_PALETTE $(SOURCES) $(LDLIBS) -o $@

skin-grid.gltf: $(EXAMPLE)/chunk-scene.gltf $(EXAMPLE)/generate-skin-grid.py
	$(PYTHON) $(EXAMPLE)/generate-skin-grid.py $< $@

skin-grid.chk: skin-grid.gltf ../../utils/pvr-model-convert/pvr-model-convert
	../../utils/pvr-model-convert/pvr-model-convert --emit-asset \
		--cooked-cache --join-strips --texture-id 7 $< $@

fixture.chk: $(EXAMPLE)/chunk-scene.gltf ../../utils/pvr-model-convert/pvr-model-convert
	../../utils/pvr-model-convert/pvr-model-convert --emit-asset \
		--cooked-cache $< $@

../../utils/pvr-model-convert/pvr-model-convert: ../../utils/pvr-model-convert/pvr-model-convert.c ../../addons/include/dc/pvr_chunk_model_table.h
	$(MAKE) -C ../../utils/pvr-model-convert

test: $(TARGET) fixture.chk $(GRID_TARGET) skin-grid.chk $(CLIP_TARGET) $(COMPACT_TARGET)
	$(PYTHON) test.py ./$(TARGET) fixture.chk
	$(PYTHON) test.py ./$(GRID_TARGET) skin-grid.chk --grid
	$(PYTHON) test.py ./$(CLIP_TARGET) skin-grid.chk --grid --clip
	$(PYTHON) test.py ./$(COMPACT_TARGET) skin-grid.chk --grid --clip
	$(PYTHON) test-workload-log.py
	$(PYTHON) test-skin-grid.py

clean:
	rm -f $(TARGET) fixture.chk $(GRID_TARGET) $(CLIP_TARGET) $(COMPACT_TARGET) skin-grid.gltf skin-grid.chk

include ../../utils/Makefile.sh4zam-state
$(COMPACT_TARGET): sh4zam-state.o $(SHZ_HOST_HEADERS)
