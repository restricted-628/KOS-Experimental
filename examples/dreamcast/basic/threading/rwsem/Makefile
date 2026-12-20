# KallistiOS ##version##
#
# basic/threading/rwsem/Makefile
# Copyright (C) 2008 Lawrence Sebald
#

TARGET = rwsem_test.elf
OBJS = rwsem_test.o

all: $(TARGET)

rwsem_test.o: ../../../common/quit.h ../../../common/heartbeat.h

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
