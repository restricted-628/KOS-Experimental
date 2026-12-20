# KallistiOS ##version##
#
# basic/threading/once/Makefile
# Copyright (C) 2009 Lawrence Sebald
#

TARGET = once_test.elf
OBJS = once_test.o

all: $(TARGET)

once_test.o: ../../../common/quit.h

include $(KOS_BASE)/Makefile.rules

clean: rm-elf
	-rm -f $(OBJS)

rm-elf:
	-rm -f $(TARGET)

$(TARGET): $(OBJS)
	kos-cc -o $(TARGET) $(OBJS)

run: $(TARGET)
	$(KOS_LOADER) $(TARGET)

dist: $(TARGET)
	-rm -f $(OBJS)
	$(KOS_STRIP) $(TARGET)

