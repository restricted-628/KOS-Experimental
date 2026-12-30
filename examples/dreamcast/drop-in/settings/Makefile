TARGET = settings.elf
OBJS = main.o
KOS_CFLAGS += $(KOS_CSTD) -Wall -Wextra -Werror -MD -MP

.PHONY: all clean run dist
all: $(TARGET)
include $(KOS_BASE)/Makefile.rules
-include main.d

LIBS = $(addprefix $(KOS_BASE)/addons/lib/$(KOS_ARCH)/,libKUI.a libconio.a libMP.a)
$(OBJS): Makefile
$(TARGET): $(OBJS) $(LIBS) $(KOS_BASE)/lib/$(KOS_ARCH)/libkallisti.a \
           $(KOS_BASE)/addons/lib/$(KOS_ARCH)/libPVR.a \
           $(KOS_BASE)/addons/lib/$(KOS_ARCH)/libsh4zam.a
	kos-cc -o $@ $(OBJS) $(LIBS)

run: $(TARGET)
	$(KOS_LOADER) $(TARGET)

dist: $(TARGET)
	$(KOS_STRIP) $(TARGET)

clean:
	$(RM) $(TARGET) $(OBJS) main.d
