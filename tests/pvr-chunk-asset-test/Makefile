CC ?= cc
CFLAGS ?= -O2
include ../Makefile.host-test
include ../../utils/Makefile.host-lz4
CFLAGS += $(HOST_LZ4_WARNINGS)
CPPFLAGS += -I../pvr-chunk-model-test/include \
            -I../../kernel/arch/dreamcast/include -I../../addons/include
LDLIBS += -lm

TARGET = pvr-chunk-asset-test
SOURCES = pvr-chunk-asset-test.c \
          ../../addons/libPVR/src/pvr_chunk_model.c \
          ../../addons/libPVR/src/pvr_chunk_asset.c ../../addons/libPVR/src/pvr_chunk_model_table.c \
          ../../addons/libLZ4/pvr_chunk_asset_lz4.c \
          ../../addons/libLZ4/lz4_frame_direct.c \
          $(LZ4_HOST_SOURCES)

.PHONY: all clean test

all: $(TARGET)

$(TARGET): $(SOURCES) $(LZ4_HOST_HEADERS) ../../addons/libLZ4/lz4_frame_internal.h
	$(CC) $(CFLAGS) $(CPPFLAGS) $(SOURCES) $(LDLIBS) -o $@

test: $(TARGET)
	./$(TARGET)

clean:
	rm -f $(TARGET)
