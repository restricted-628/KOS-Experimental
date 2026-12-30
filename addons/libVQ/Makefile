CC ?= cc
AR ?= ar
CFLAGS ?= -O3
PVR_DIR = ../../utils/pvrtex
PRIVATE_FLAGS = -I. -I$(PVR_DIR) -I$(PVR_DIR)/libavutil -DCONFIG_MEMORY_POISONING=0 -DHAVE_FAST_UNALIGNED=0
PVR_OBJS = pvr_texture.o vqcompress.o tddither.o mycommon.o stb_image_resize_impl.o \
	elbg.o mem.o log.o bprint.o avstring.o lfg.o crc.o md5.o
OBJS = vq.o vq_fit.o vq_runtime.o vq_encode.o vq_vector.o vq_legacy_train.o vq_vqf.o vq_shared.o mip_filter.o pvr_texture_encoder.o $(PVR_OBJS)
.PHONY: all test clean
all: libVQ.a
libVQ.a: $(OBJS)
	$(AR) rcs $@ $^
vq_fit.o vq_runtime.o: %.o: %.c vq_internal.h vq_encode.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -std=c11 -c $< -o $@
vq.o: vq.c vq.h vq_metric.h vq_encode.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -std=c11 -c $< -o $@
pvr_texture_encoder.o: pvr_texture_encoder.c pvr_texture_encoder.h
	$(CC) $(CPPFLAGS) $(PRIVATE_FLAGS) $(CFLAGS) -std=gnu17 -MMD -MP -c $< -o $@
vq_encode.o: vq_encode.c vq_encode.h pvr_texture_encoder.h
	$(CC) $(CPPFLAGS) $(PRIVATE_FLAGS) $(CFLAGS) -std=gnu17 -MMD -MP -c $< -o $@
vq_vqf.o: vq_vqf.c vq_encode.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -std=c11 -c $< -o $@
vq_vector.o: vq_vector.c vq_encode.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -std=c11 -c $< -o $@
vq_legacy_train.o: vq_legacy_train.c vq_encode.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -std=c11 -c $< -o $@
vq_shared.o: vq_shared.c vq_shared.h vq_encode.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -std=c11 -c $< -o $@
mip_filter.o: mip_filter.c mip_filter.h pvr_texture_encoder.h
	$(CC) $(CPPFLAGS) $(PRIVATE_FLAGS) $(CFLAGS) -std=gnu17 -MMD -MP -c $< -o $@
$(PVR_OBJS): %.o: $(PVR_DIR)/%.c
	$(CC) $(CPPFLAGS) $(PRIVATE_FLAGS) $(CFLAGS) -std=gnu17 -MMD -MP -c $< -o $@
-include $(OBJS:.o=.d)
test: test-vq test-encode test-shared test-shared-dc test-runtime
	./test-vq
	./test-encode
	./test-shared
	./test-shared-dc
	./test-runtime
test-runtime: test_runtime.c vq_encode.h libVQ.a
	$(CC) $(CPPFLAGS) $(CFLAGS) -std=c11 test_runtime.c libVQ.a -lm -o $@
test-vq: test.c vq.c vq.h vq_metric.h vq_encode.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -std=c11 test.c vq.c -lm -o $@
test-encode: test_encode.c vq_encode.h vq_metric.h libVQ.a
	$(CC) $(CPPFLAGS) $(CFLAGS) -std=c11 test_encode.c libVQ.a -lm -o $@
test-shared: test_shared.c vq_shared.h vq_encode.h libVQ.a
	$(CC) $(CPPFLAGS) $(CFLAGS) -std=c11 test_shared.c libVQ.a -lm -o $@
test-shared-dc: ../include/kos/asset_checks.h test_shared_dc.c vq_shared_dc.c vq_shared_dc.h tests/shared-dc/dc/pvr.h vq_shared.c vq_shared.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -Itests/shared-dc -I../include -std=c11 test_shared_dc.c vq_shared_dc.c vq_shared.c -o $@
# Optional KOS target, never linked into the host tools.
.PHONY: dreamcast
dreamcast: libVQ-dc.a
test-runtime.elf: test_runtime.c libVQ-dc.a
	kos-cc -Wall -Wextra -Werror test_runtime.c libVQ-dc.a -o $@
DC_OBJS = vq_fit.dc.o vq_runtime.dc.o vq_vqf.dc.o vq_shared.dc.o vq_shared_dc.dc.o
libVQ-dc.a: $(DC_OBJS)
	kos-ar rcs $@ $^
%.dc.o: %.c Makefile
	kos-cc -std=gnu17 -Wall -Wextra -Werror -MD -MP -c $< -o $@
-include $(DC_OBJS:.o=.d)

clean:
	$(RM) *.dc.o *.dc.d libVQ-dc.a test-runtime test-runtime.elf
	$(RM) $(OBJS) $(OBJS:.o=.d) libVQ.a test-vq test-encode test-shared test-shared-dc
