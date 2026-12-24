# KallistiOS ##version##

HOST_CC ?= cc
TARGET = vq-shared.elf
OBJS = vq_shared.o shared_pack.o shared_dc.o
VQ_DIR = ../../../../addons/libVQ
KOS_CFLAGS += -I$(VQ_DIR)

.PHONY: all clean
all: $(TARGET)

include $(KOS_BASE)/Makefile.rules

$(TARGET): $(OBJS) $(KOS_BASE)/lib/$(KOS_ARCH)/libkallisti.a
	kos-cc -o $@ $(OBJS)

vq_shared.o: assets.h

assets.h: pack.c $(VQ_DIR)/vq_shared.c $(VQ_DIR)/vq_shared.h $(VQ_DIR)/vq_encode.h
	$(HOST_CC) -std=c11 -Wall -Wextra -Werror -I$(VQ_DIR) pack.c $(VQ_DIR)/vq_shared.c -o pack-host
	./pack-host > $@.tmp && mv $@.tmp $@

shared_pack.o: $(VQ_DIR)/vq_shared.c $(VQ_DIR)/vq_shared.h
	kos-cc -c -o $@ $<

shared_dc.o: $(VQ_DIR)/vq_shared_dc.c $(VQ_DIR)/vq_shared_dc.h $(VQ_DIR)/vq_shared.h
	kos-cc -c -o $@ $<

clean:
	$(RM) $(TARGET) $(OBJS) assets.h assets.h.tmp pack-host
