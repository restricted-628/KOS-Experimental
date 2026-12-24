CC ?= cc
CFLAGS ?= -O2
include ../Makefile.host-test
include ../../utils/Makefile.host-lz4
CFLAGS += $(HOST_LZ4_WARNINGS)
CPPFLAGS += -Iinclude -I../pvr-chunk-model-test/include \
            -I../../kernel/arch/dreamcast/include -I../../addons/include \
            -include test-alloc.h -DLZ4F_HEAPMODE=1
TARGET = lz4-adapter-test
SOURCES = test.c test-alloc.c \
          ../../addons/libLZ4/lz4_block_service.c \
          ../../addons/libLZ4/pvr_chunk_asset_lz4.c \
          ../../addons/libLZ4/lz4_frame_direct.c \
          ../../addons/libLZ4/vmu_lz4.c \
          $(LZ4_HOST_SOURCES)
HEADERS = ../../addons/libLZ4/pvr_chunk_asset_lz4_packed.inc \
          ../../addons/include/kos/asset_checks.h test-alloc.h frame-cases.h block-cases.h workspace-cases.h $(wildcard include/*/*.h) \
          ../../addons/libLZ4/lz4_frame_internal.h \
          ../../addons/include/kos/vmu_lz4.h \
          ../../addons/include/kos/lz4_block_service.h \
          ../../addons/include/kos/pvr_chunk_asset_lz4.h \
          ../../addons/include/kos/pvr_chunk_asset_lz4_service.h \
          ../../addons/libLZ4/pvr_chunk_asset_lz4_service.c

.PHONY: all test clean
all: $(TARGET)
$(TARGET): $(SOURCES) $(LZ4_HOST_HEADERS) $(HEADERS)
	$(CC) $(CFLAGS) $(CPPFLAGS) $(SOURCES) -o $@
$(TARGET)-sh: $(SOURCES) $(LZ4_HOST_HEADERS) $(HEADERS)
	$(CC) $(CFLAGS) $(CPPFLAGS) -D__sh__ $(SOURCES) -o $@
test: $(TARGET) $(TARGET)-sh
	./$(TARGET)
	./$(TARGET)-sh
clean:
	rm -f $(TARGET) $(TARGET)-sh
