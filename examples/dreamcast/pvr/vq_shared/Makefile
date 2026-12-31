# KallistiOS ##version##

HOST_CC ?= cc
TARGET = vq-shared.elf
OBJS = vq_shared.o
VQ_LIB = $(VQ_DIR)/libVQ-dc.a
VQ_DIR = ../../../../addons/libVQ
KOS_CFLAGS += -I$(VQ_DIR)

.PHONY: all clean
all: $(TARGET)

include $(KOS_BASE)/Makefile.rules

.PHONY: refresh-vq
$(VQ_LIB): refresh-vq
	$(MAKE) -C $(VQ_DIR) dreamcast

$(TARGET): $(OBJS) $(VQ_LIB) $(KOS_BASE)/lib/$(KOS_ARCH)/libkallisti.a
	kos-cc -o $@ $(OBJS) $(VQ_LIB)

vq_shared.o: assets.h $(VQ_DIR)/vq_animation.h $(VQ_DIR)/../include/dc/pvr_image.h \
    $(VQ_DIR)/../include/dc/pvr_image_sequence.h $(VQ_DIR)/../include/dc/pvr_image_extent.h

assets.h: pack.c $(VQ_DIR)/vq_shared.c $(VQ_DIR)/vq_shared.h $(VQ_DIR)/vq_encode.h
	$(HOST_CC) -std=c11 -Wall -Wextra -Werror -I$(VQ_DIR) pack.c $(VQ_DIR)/vq_shared.c -o pack-host
	./pack-host > $@.tmp && mv $@.tmp $@

clean:
	$(RM) $(TARGET) $(OBJS) assets.h assets.h.tmp pack-host
