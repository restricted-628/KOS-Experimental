include ../Makefile.host-test
include ../../utils/Makefile.host-lz4
AFS = ../../addons/libkosdec/libAFS
ROOT = ../../addons/libLZ4
CPPFLAGS += -Iinclude -I$(AFS)/include -I../lz4-adapter-test/include -I../pvr-chunk-model-test/include -I$(ROOT)
CFLAGS += -O2 $(HOST_LZ4_WARNINGS)
SOURCES = test.c $(AFS)/src/afs.c $(ROOT)/lz4_seek.c $(ROOT)/lz4_seek_iso.c \
          $(LZ4_HOST_LIB)/lz4.c $(LZ4_HOST_LIB)/xxhash.c
.PHONY: test clean
test:
	$(MAKE) -C ../../utils/lz4pack
	$(CC) $(CFLAGS) $(CPPFLAGS) $(SOURCES) -o seek-test
	python3 test.py
	$(CC) $(CFLAGS) $(CPPFLAGS) -D__sh__ $(filter-out %/xxhash.c,$(SOURCES)) -o seek-target-test
	python3 test.py ./seek-target-test
clean:
	rm -f seek-test seek-target-test
