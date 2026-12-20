CC ?= cc
CFLAGS ?= -O2
include ../Makefile.host-test
CPPFLAGS += -I../../utils/host/geometry/include \
            -I../../kernel/arch/dreamcast/include
LDLIBS += -lm

TARGET = pvr-cell-test
DREAMCAST_TARGET = pvr-cell-test.elf
SOURCES = pvr-cell-test.c \
          ../../addons/libPVR/src/pvr_cell.c \
          ../../addons/libPVR/src/pvr_cell_asset.c \
          ../../addons/libPVR/src/pvr_sprite_geometry.c \
          ../../addons/libPVR/src/pvr_geometry.c

.PHONY: all clean dreamcast test

all: $(TARGET)

$(TARGET): ../../addons/libPVR/src/pvr_billboard_internal.h \
           ../../addons/libPVR/src/pvr_2d_rotation.h
$(TARGET): $(SOURCES)
	$(CC) $(CFLAGS) $(CPPFLAGS) $(SOURCES) $(LDLIBS) -o $@

test: $(TARGET)
	./$(TARGET)

dreamcast: $(DREAMCAST_TARGET)

$(DREAMCAST_TARGET): pvr-cell-test.c $(KOS_BASE)/lib/$(KOS_ARCH)/libkallisti.a $(KOS_BASE)/addons/lib/$(KOS_ARCH)/libPVR.a \
                    $(KOS_BASE)/addons/lib/$(KOS_ARCH)/libsh4zam.a
	kos-cc $(KOS_CSTD) -Wall -Wextra $< -lm -o $@

clean:
	rm -f $(TARGET) $(DREAMCAST_TARGET)
	rm -rf $(TARGET).dSYM

include ../../utils/Makefile.sh4zam-state
