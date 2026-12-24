# Build the host packer against the same codec as the target.
include ../Makefile.host
include ../Makefile.host-lz4
CPPFLAGS += -I../../addons/libLZ4 -I../host/chunk/include
CFLAGS += -O2 $(HOST_LZ4_WARNINGS)

lz4pack: lz4pack.c ../../addons/libLZ4/lz4_seek.c ../../addons/libLZ4/lz4_seek_internal.h \
         ../../addons/include/kos/lz4_seek.h ../../addons/libLZ4/lz4_seek_format.h $(LZ4_HOST_HEADERS) \
         $(LZ4_HOST_LIB)/lz4.c $(LZ4_HOST_LIB)/xxhash.c
	$(CC) $(CFLAGS) $(CPPFLAGS) $(filter %.c,$^) -o $@

.PHONY: clean
clean:
	rm -f lz4pack
