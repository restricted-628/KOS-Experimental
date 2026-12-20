#
# YUV422 Converter example
# (c)2023 Andy Barajas
#  

TARGET = yuv422.elf
OBJS = yuv422.o romdisk.o
KOS_ROMDISK_DIR = romdisk

all: $(TARGET)

yuv422.o: ../planar.h

include $(KOS_BASE)/Makefile.rules

.PHONY: flycast
flycast: yuv422-cpu.elf

yuv422-cpu.elf: yuv422.c ../planar.h romdisk.o
	kos-cc -DCPU_422=1 -o $@ yuv422.c romdisk.o

clean: rm-elf
	-rm -f $(OBJS) romdisk.* yuv422-cpu.elf

rm-elf:
	-rm -f $(TARGET) romdisk.*

$(TARGET): $(OBJS)
	kos-cc -o $(TARGET) $(OBJS)

run: $(TARGET)
	$(KOS_LOADER) $(TARGET)

dist: $(TARGET)
	-rm -f $(OBJS)
	$(KOS_STRIP) $(TARGET)
