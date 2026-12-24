# KallistiOS ##version##
#
# utils/pvr-model-convert/Makefile
# Copyright (C) 2026 Joseph Black
#

CC ?= cc
PYTHON ?= python3
CFLAGS ?= -O2
include ../Makefile.host
include ../Makefile.host-lz4
CFLAGS += $(HOST_LZ4_WARNINGS)
CPPFLAGS += -Iinclude -I../host/chunk/include \
            -I../../kernel/arch/dreamcast/include \
            -I../../addons/include -I../pvrtex
LDLIBS += -lm

TARGET = pvr-model-convert
SOURCES = pvr-model-convert.c pvr-scene-ir.c pvr-skeleton-ir.c \
	  pvr-model-table-ir.c pvr-uv-ir.c pvr-reference-ir.c cgltf.c \
          ../../addons/libPVR/src/pvr_chunk_model.c \
          ../../addons/libPVR/src/pvr_chunk_asset.c \
          ../../addons/libPVR/src/pvr_chunk_model_table.c \
          ../../addons/libPVR/src/pvr_chunk_render.c \
          ../../addons/libPVR/src/pvr_chunk_cache.c \
          ../../addons/libPVR/src/pvr_chunk_cache_asset.c \
          ../../addons/libPVR/src/pvr_frustum.c \
          ../../addons/libPVR/src/pvr_geometry.c \
          ../../addons/libPVR/src/pvr_chunk_resource_asset.c \
          ../../addons/libPVR/src/pvr_chunk_texture_asset.c \
          ../../addons/libPVR/src/pvr_chunk_volume_asset.c \
          ../../addons/libPVR/src/pvr_chunk_scene.c \
          ../../addons/libPVR/src/pvr_chunk_scene_asset.c \
          ../../addons/libPVR/src/pvr_chunk_layer_asset.c \
          ../../addons/libPVR/src/pvr_chunk_layer_images.c \
          ../../addons/libPVR/src/pvr_chunk_uv_asset.c \
          ../../addons/libPVR/src/pvr_chunk_skin_asset.c \
          ../../addons/libPVR/src/pvr_chunk_skeleton_asset.c \
          ../../addons/libPVR/src/pvr_chunk_shape_asset.c \
          ../../addons/libPVR/src/pvr_chunk_animation_asset.c \
          ../../addons/libPVR/src/pvr_chunk_morph_animation_asset.c \
          ../../addons/libPVR/src/pvr_chunk_animation_catalog.c \
          ../../addons/libPVR/src/pvr_lighting.c \
          ../../addons/libPVR/src/matrix_compose.c \
          ../../addons/libLZ4/pvr_chunk_asset_lz4.c \
          ../../addons/libLZ4/lz4_frame_direct.c \
          $(LZ4_HOST_SOURCES) \
          ../pvrtex/stb_image_impl.c

.PHONY: all clean install test

all: $(TARGET)

$(TARGET): $(SOURCES) $(LZ4_HOST_HEADERS) ../../addons/libLZ4/lz4_frame_internal.h \
           ../../addons/include/dc/pvr_chunk_model_table.h \
           ../../addons/libPVR/src/pvr_chunk_packed.h pvr-uv-ir.h pvr-reference-ir.h
	$(CC) $(CFLAGS) $(CPPFLAGS) $(SOURCES) $(LDLIBS) -o $@

test: $(TARGET)
	$(MAKE) -C ../pvr-model-inspect
	./test.py ./$(TARGET) ../pvr-model-inspect/pvr-model-inspect
	$(PYTHON) test-vertex-normals.py ./$(TARGET)

install: $(TARGET)
	install -m 755 $(TARGET) $(DC_TOOLS_BASE)/

clean:
	rm -f $(TARGET)

include ../Makefile.sh4zam-state
