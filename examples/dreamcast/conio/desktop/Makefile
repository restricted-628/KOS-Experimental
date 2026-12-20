TARGET = desktop.elf
OBJS = desktop.o
KOS_CFLAGS += -Wall -Wextra -Werror -MD -MP

all: $(TARGET)
include $(KOS_BASE)/Makefile.rules
-include desktop.d

UI_LIBS = $(addprefix $(KOS_BASE)/addons/lib/dreamcast/,libKUI.a libkosh.a libconio.a)
$(TARGET): $(OBJS) $(UI_LIBS) $(KOS_BASE)/lib/$(KOS_ARCH)/libkallisti.a
	kos-cc -o $@ $(OBJS) $(UI_LIBS)

run: $(TARGET)
	$(KOS_LOADER) $(TARGET)

clean:
	$(RM) $(TARGET) $(OBJS) desktop.d

# KOS installs public addon headers on the system include path.
$(OBJS): Makefile
