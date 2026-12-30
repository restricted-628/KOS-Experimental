CC ?= cc
CFLAGS ?= -O2
include ../Makefile.host-test
CPPFLAGS += -Iinclude -I../../utils/host/chunk/include \
	-I../../kernel/arch/dreamcast/include -DWIRE_COUNT_PROJECTION \
	-DPVR_CHUNK_CACHE_ASSET_TEST
LDLIBS += -lm

TARGET = pvr-chunk-cache-test
DREAMCAST_TARGET = pvr-chunk-cache-test.elf
SOURCES = pvr-chunk-cache-test.c \
	../../addons/libPVR/src/pvr_chunk_model.c \
	../../addons/libPVR/src/pvr_chunk_render.c \
	../../addons/libPVR/src/pvr_chunk_cache.c \
	../../addons/libPVR/src/pvr_chunk_cache_asset.c \
	../../addons/libPVR/src/pvr_chunk_toon.c \
	wire-projection-probe.c \
	../../addons/libPVR/src/pvr_frustum.c \
	../../addons/libPVR/src/pvr_geometry.c \
	../../addons/libPVR/src/pvr_lighting.c \
	../../addons/libPVR/src/pvr_toon.c

.PHONY: all clean dreamcast test

all: $(TARGET)

$(TARGET): $(SOURCES) ../../examples/dreamcast/sh4zam/integration/toon-draw-fixtures.h ../../examples/dreamcast/sh4zam/integration/wire-draw-fixtures.h ../../examples/dreamcast/sh4zam/integration/two-volume-toon-fixtures.h \
           ../../addons/libPVR/src/pvr_chunk_wire.c
$(TARGET): ../../addons/libPVR/src/pvr_frustum_internal.h
	$(CC) $(CFLAGS) $(CPPFLAGS) $(SOURCES) $(LDLIBS) -o $@

test: $(TARGET)
	./$(TARGET)

dreamcast: $(DREAMCAST_TARGET)

$(DREAMCAST_TARGET): pvr-chunk-cache-test.c ../../examples/dreamcast/sh4zam/integration/toon-draw-fixtures.h ../../examples/dreamcast/sh4zam/integration/wire-draw-fixtures.h ../../examples/dreamcast/sh4zam/integration/two-volume-toon-fixtures.h
	kos-cc $(KOS_CSTD) -Wall -Wextra $< -lm -o $@

clean:
	rm -f $(TARGET) $(DREAMCAST_TARGET)
	rm -rf $(TARGET).dSYM

include ../../utils/Makefile.sh4zam-state
