CC ?= cc
CFLAGS ?= -O2
include ../Makefile.host-test
CPPFLAGS += -I../../utils/host/geometry/include -I../../kernel/arch/dreamcast/include
LDLIBS += -lm

TARGET = pvr-geometry-test
SOURCES = pvr-geometry-test.c \
          ../../addons/libPVR/src/pvr_geometry.c \
          ../../addons/libPVR/src/pvr_sprite_geometry.c \
          ../../addons/libPVR/src/pvr_frustum.c

.PHONY: all clean test

all: $(TARGET)

$(TARGET): ../../addons/libPVR/src/pvr_billboard_internal.h \
           ../../addons/libPVR/src/pvr_2d_rotation.h
$(TARGET): $(SOURCES) ../../addons/libPVR/src/pvr_frustum_internal.h
	$(CC) $(CFLAGS) $(CPPFLAGS) $(SOURCES) $(LDLIBS) -o $@

test: $(TARGET)
	./$(TARGET)

clean:
	rm -f $(TARGET)

include ../../utils/Makefile.sh4zam-state
