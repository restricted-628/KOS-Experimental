TARGET = chunk-model.elf
OBJS = main.o gem.o
CONVERT = $(KOS_BASE)/utils/pvr-model-convert/pvr-model-convert
KOS_CFLAGS += $(KOS_CSTD) -Wall -Wextra -Werror -MD -MP

.PHONY: all clean run dist
all: $(TARGET)
include $(KOS_BASE)/Makefile.rules
-include main.d gem.d

$(CONVERT):
	$(MAKE) -C $(KOS_BASE)/utils/pvr-model-convert CC=cc

gem.c: gem.obj $(CONVERT)
	$(CONVERT) --join-strips --emit-c gem $< $@

$(OBJS): Makefile
$(TARGET): $(OBJS) $(KOS_BASE)/lib/$(KOS_ARCH)/libkallisti.a \
           $(KOS_BASE)/addons/lib/$(KOS_ARCH)/libPVR.a \
           $(KOS_BASE)/addons/lib/$(KOS_ARCH)/libsh4zam.a
	kos-cc -o $@ $(OBJS)

run: $(TARGET)
	$(KOS_LOADER) $(TARGET)

dist: $(TARGET)
	$(KOS_STRIP) $(TARGET)

clean:
	$(RM) $(TARGET) $(OBJS) main.d gem.c gem.d
