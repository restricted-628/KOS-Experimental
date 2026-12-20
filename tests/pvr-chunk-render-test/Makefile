CC ?= cc
CFLAGS ?= -O2
include ../Makefile.host-test
CPPFLAGS += -I../../utils/host/chunk/include -I../../kernel/arch/dreamcast/include
LDLIBS += -lm

TARGET = pvr-chunk-render-test
SOURCES = pvr-chunk-render-test.c \
          ../../addons/libPVR/src/pvr_chunk_model.c \
          ../../addons/libPVR/src/pvr_chunk_route.c \
          ../../addons/libPVR/src/pvr_chunk_render.c \
          ../../addons/libPVR/src/pvr_frustum.c \
          ../../addons/libPVR/src/pvr_geometry.c

.PHONY: all clean test

all: $(TARGET)

$(TARGET): $(SOURCES)
	$(CC) $(CFLAGS) $(CPPFLAGS) $(SOURCES) $(LDLIBS) -o $@

test: $(TARGET)
	./$(TARGET)

clean:
	rm -f $(TARGET)

include ../../utils/Makefile.sh4zam-state
