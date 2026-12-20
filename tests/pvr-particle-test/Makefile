CC ?= cc
CFLAGS ?= -O2
include ../Makefile.host-test
CPPFLAGS += -I../../utils/host/geometry/include \
            -I../../kernel/arch/dreamcast/include
LDLIBS += -lm

TARGET = pvr-particle-test
SOURCES = pvr-particle-test.c \
          ../../addons/libPVR/src/pvr_chunk_model.c \
          ../../addons/libPVR/src/pvr_particle.c \
          ../../addons/libPVR/src/pvr_geometry.c

.PHONY: all clean test

all: $(TARGET)

$(TARGET): ../../addons/libPVR/src/pvr_billboard_internal.h \
           ../../addons/libPVR/src/pvr_2d_rotation.h
$(TARGET): $(SOURCES)
	$(CC) $(CFLAGS) $(CPPFLAGS) $(SOURCES) $(LDLIBS) -o $@

test: $(TARGET)
	./$(TARGET)

clean:
	rm -rf $(TARGET) $(TARGET).dSYM

include ../../utils/Makefile.sh4zam-state
