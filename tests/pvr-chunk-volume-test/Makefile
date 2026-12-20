CC ?= cc
CFLAGS ?= -O2
include ../Makefile.host-test
CPPFLAGS += -I../pvr-deform-test/include \
	-I../../utils/pvr-model-convert \
	-I../../kernel/arch/dreamcast/include
LDLIBS += -lm

TARGET = pvr-chunk-volume-test
DREAMCAST_TARGET = pvr-chunk-volume-test.elf
SOURCES = pvr-chunk-volume-test.c \
	../../utils/pvr-model-convert/pvr-scene-ir.c \
	../../addons/libPVR/src/pvr_chunk_model.c \
	../../addons/libPVR/src/pvr_chunk_volume_asset.c \
	../../addons/libPVR/src/pvr_chunk_skin_asset.c \
	../../addons/libPVR/src/pvr_chunk_shape_asset.c \
	../../addons/libPVR/src/pvr_chunk_scene.c \
	../../addons/libPVR/src/pvr_chunk_animation_asset.c

.PHONY: all clean dreamcast test

all: $(TARGET)

$(TARGET): $(SOURCES)
	$(CC) $(CFLAGS) $(CPPFLAGS) $(SOURCES) $(LDLIBS) -o $@

test: $(TARGET)
	./$(TARGET)

dreamcast: $(DREAMCAST_TARGET)

$(DREAMCAST_TARGET): pvr-chunk-volume-test.c \
	../../utils/pvr-model-convert/pvr-scene-ir.c
	kos-cc $(KOS_CSTD) -Wall -Wextra -I../../utils/pvr-model-convert $^ -lm -o $@

clean:
	rm -f $(TARGET) $(DREAMCAST_TARGET)
	rm -rf $(TARGET).dSYM
