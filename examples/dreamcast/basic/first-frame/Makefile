# KOS Experimental / first frame
TARGET = first-frame.elf
OBJS = main.o
KOS_CFLAGS += $(KOS_CSTD)

.PHONY: all clean run dist
all: $(TARGET)

include $(KOS_BASE)/Makefile.rules

$(TARGET): $(OBJS) $(KOS_BASE)/lib/$(KOS_ARCH)/libkallisti.a \
           $(KOS_BASE)/addons/lib/$(KOS_ARCH)/libPVR.a \
           $(KOS_BASE)/addons/lib/$(KOS_ARCH)/libsh4zam.a
	kos-cc -o $@ $(OBJS)

run: $(TARGET)
	$(KOS_LOADER) $(TARGET)

dist: $(TARGET)
	$(KOS_STRIP) $(TARGET)

clean:
	$(RM) $(OBJS) $(TARGET)
