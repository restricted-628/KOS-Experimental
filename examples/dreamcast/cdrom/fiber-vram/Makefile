# KallistiOS ##version##
TARGET = fiber-vram.elf
OBJS = fiber-vram.o
HOST_CC ?= cc
ASSET = texture.bin

.PHONY: all clean verify
all: $(TARGET) verify
include $(KOS_BASE)/Makefile.rules

fiber-vram.o: texture-pattern.h
make-texture.exe: make-texture.c texture-pattern.h
	$(HOST_CC) -std=c17 -O2 -Wall -Wextra -Werror -o $@ make-texture.c
$(ASSET): make-texture.exe
	./make-texture.exe $@
verify: $(ASSET) make-texture.exe
	./make-texture.exe --verify $(ASSET)
$(TARGET): $(OBJS) $(KOS_BASE)/lib/$(KOS_ARCH)/libkallisti.a
	kos-cc -o $@ $(OBJS)
clean:
	-rm -f $(TARGET) $(OBJS) $(ASSET) make-texture.exe
