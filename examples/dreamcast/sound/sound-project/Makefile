TARGET = sound-project.elf
all: $(TARGET)
include $(KOS_BASE)/Makefile.rules

sounds.h cues.h markers.h &: build.py $(wildcard $(KOS_BASE)/utils/aica/*.py) \
    $(KOS_BASE)/utils/aica/check-pack.c $(KOS_BASE)/addons/libSND/src/snd_pack.c \
    $(KOS_BASE)/kernel/arch/dreamcast/sound/snd_dsp_program.c $(KOS_BASE)/utils/bin2c/bin2c
	python3 build.py
main.o: sounds.h cues.h markers.h $(wildcard $(KOS_BASE)/addons/include/dc/sound/*.h)
$(TARGET): main.o $(KOS_BASE)/lib/$(KOS_ARCH)/libkallisti.a $(KOS_BASE)/addons/lib/$(KOS_ARCH)/libSND.a
	kos-cc -o $@ main.o -lSND
clean:
	-rm -f $(TARGET) main.o sounds.h cues.h markers.h
run: $(TARGET)
	$(KOS_LOADER) $(TARGET)
