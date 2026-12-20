CC ?= cc
CFLAGS ?= -O2
include ../Makefile.host-test
CPPFLAGS += -I../../utils/host/chunk/include \
            -I../pvr-chunk-binding-test/include \
            -I../pvr-chunk-model-test/include \
            -I../pvr-chunk-texture-asset-test/include \
            -I../../utils/pvr-model-convert \
            -I../../kernel/arch/dreamcast/include
LDLIBS += -lm

TARGET = pvr-chunk-scene-test
SOURCES = pvr-chunk-scene-test.c \
          ../../utils/pvr-model-convert/pvr-scene-ir.c \
          ../../utils/pvr-model-convert/pvr-model-table-ir.c \
          ../../addons/libPVR/src/pvr_chunk_model.c \
          ../../addons/libPVR/src/pvr_chunk_asset.c \
          ../../addons/libPVR/src/pvr_chunk_model_table.c \
          ../../addons/libPVR/src/pvr_chunk_volume_asset.c \
          ../../addons/libPVR/src/pvr_chunk_scene.c \
          ../../addons/libPVR/src/pvr_chunk_scene_asset.c \
          ../../addons/libPVR/src/pvr_chunk_layer_asset.c \
          ../../addons/libPVR/src/pvr_chunk_layer_images.c \
          ../../addons/libPVR/src/pvr_chunk_texture_asset.c \
          ../../addons/libPVR/src/pvr_chunk_uv_asset.c \
          ../../addons/libPVR/src/pvr_chunk_render.c \
          ../../addons/libPVR/src/pvr_geometry.c \
          ../../addons/libPVR/src/pvr_frustum.c \
          ../../addons/libPVR/src/pvr_chunk_skin_asset.c \
          ../../addons/libPVR/src/pvr_chunk_shape_asset.c \
          ../../addons/libPVR/src/pvr_chunk_animation_asset.c \
          ../../addons/libPVR/src/pvr_chunk_morph_animation_asset.c

.PHONY: all clean test dreamcast

all: $(TARGET)

$(TARGET): $(SOURCES)
	$(CC) $(CFLAGS) $(CPPFLAGS) $(SOURCES) $(LDLIBS) -o $@

test: $(TARGET)
	./$(TARGET)

dreamcast: pvr-chunk-scene-test.elf

pvr-chunk-scene-test.elf: pvr-chunk-scene-test.c \
                        ../../utils/pvr-model-convert/pvr-scene-ir.c \
                        ../../utils/pvr-model-convert/pvr-model-table-ir.c \
                        $(KOS_BASE)/lib/$(KOS_ARCH)/libkallisti.a $(KOS_BASE)/addons/lib/$(KOS_ARCH)/libPVR.a
	kos-cc $(KOS_CSTD) -Wall -Wextra -Werror -I../../utils/pvr-model-convert \
		pvr-chunk-scene-test.c ../../utils/pvr-model-convert/pvr-scene-ir.c \
		../../utils/pvr-model-convert/pvr-model-table-ir.c -lm -o $@

clean:
	rm -f $(TARGET) pvr-chunk-scene-test.elf
	rm -rf $(TARGET).dSYM

include ../../utils/Makefile.sh4zam-state
