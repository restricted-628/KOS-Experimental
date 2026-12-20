TARGET = voice-commands.elf
all: $(TARGET)
include $(KOS_BASE)/Makefile.rules

main.o: main.c $(KOS_BASE)/addons/include/dc/sound/record.h
$(TARGET): main.o $(KOS_BASE)/lib/$(KOS_ARCH)/libkallisti.a $(KOS_BASE)/addons/lib/$(KOS_ARCH)/libSND.a
	kos-cc -o $@ main.o -lSND

clean:
	-$(RM) $(TARGET) main.o
run: $(TARGET)
	$(KOS_LOADER) $(TARGET)
