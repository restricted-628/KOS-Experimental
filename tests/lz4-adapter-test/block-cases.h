/* Independent blocks on the same service stack and workspace. */
#include <kos/lz4_block_service.h>
#define LZ4_STATIC_LINKING_ONLY
#include <lz4.h>

static lz4_block_service_t *blocks;
static lz4_block_job_t repeat;
static uint8_t *workspace;
static unsigned consumed;
static size_t packed_size;

static int consume(void *data, size_t bytes, void *scratch, size_t size, void *ctx) {
    assert(!test_irq_depth && ctx == &repeat);
    assert(bytes == 4096 && !memcmp(data, plain, bytes));
    assert(!lz4_block_poll(&repeat, NULL));
    assert(lz4_block_cancel(&repeat) < 0 && errno == EBUSY);
    assert(lz4_block_service_destroy(blocks) < 0 && errno == EBUSY);
    if(!consumed)
        workspace = scratch;
    if(repeat.destination) {
        assert(scratch == workspace && size == 4096);
        memset(scratch, 0xdd, size);
    }
    else {
        assert(!scratch && !size && data == workspace);
    }
    ++consumed;
    return consumed == 10 ? EDOM : 0;
}

static void repeat_block(fiber_service_t *self) {
    size_t n = 0;
    int rc = lz4_block_poll(&repeat, &n);
    if(repeat.consume && consumed == 10)
        assert(rc < 0 && errno == EDOM);
    else {
        assert(rc == 1);
        if(repeat.consume)
            assert(n == 4096);
        else {
            assert(n && n < 4096);
            packed_size = n;
        }
    }
    if(self->yields < 32) {
        if(repeat.consume)
            repeat.destination = self->yields % 2 ? NULL : output;
        assert(!lz4_block_submit(blocks, &repeat));
    }
}

/* Cross the 16-bit hash offset rollover and recover from a full output. */
static void small_block(fiber_service_t *self) {
    size_t n = 0;
    int rc = lz4_block_poll(&repeat, &n);

    if(repeat.destination_bytes == 1)
        assert(rc < 0 && errno == ENOSPC);
    else {
        int bytes = (int)repeat.source_bytes;
        assert(rc == 1 && n > 0);
        assert(LZ4_decompress_safe((char *)encoded, (char *)output,
                                   (int)n, bytes) == bytes);
        assert(!memcmp(output, plain, repeat.source_bytes));
    }
    if(self->yields < 256) {
        repeat.source_bytes = 256 + self->yields;
        repeat.destination_bytes = self->yields == 7 ? 1 : sizeof(encoded);
        plain[self->yields] ^= 0xa5;
        assert(!lz4_block_submit(blocks, &repeat));
    }
}

static void run_blocks(fiber_service_executor_t *executor, unsigned turns) {
    fiber_service_t *fiber = &executor->service;
    size_t calls = test_alloc_calls;
    test_alloc_fail_at = calls + 1;
    fiber->entry(fiber, fiber->data);
    assert(fiber->yields == turns && test_alloc_calls == calls);
    lz4_block_job_t probe = { .source = plain, .source_bytes = 1,
        .destination = output, .destination_bytes = 1 };
    assert(lz4_block_submit(blocks, &probe) < 0 && errno == ECANCELED);
    assert(!lz4_block_service_destroy(blocks));
    test_alloc_fail_at = 0;
    assert(!test_irq_depth && !test_alloc_live);
}

static void block_cases(void) {
    uint8_t stack[64];
    fiber_service_executor_t e = {0};
    for(size_t i = 1; i <= 2; ++i) {
        test_alloc_fail_at = test_alloc_calls + i;
        assert(!lz4_block_service_add(&e, stack, sizeof(stack),
                                      LZ4_BLOCK_ENCODE, 1, 4096, 0));
        assert(errno == ENOMEM && !test_alloc_live);
    }
    test_alloc_fail_at = 0;
    for(unsigned i = 0; i < 4096; ++i)
        plain[i] = (uint8_t)(i * 3);
    repeat = (lz4_block_job_t){ .source = plain, .source_bytes = 4096,
        .destination = encoded, .destination_bytes = sizeof(encoded) };
    blocks = lz4_block_service_add(&e, stack, sizeof(stack), LZ4_BLOCK_ENCODE,
                                   1, 4096, 0);
    assert(blocks && !lz4_block_submit(blocks, &repeat));
    assert(lz4_block_submit(blocks, &repeat) < 0 && errno == EBUSY);
    lz4_block_job_t other = { .source = plain, .source_bytes = 4096,
        .destination = output, .destination_bytes = 1 };
    assert(lz4_block_submit(blocks, &other) < 0 && errno == EAGAIN);
    yield_observer = repeat_block;
    run_blocks(&e, 32);

    e = (fiber_service_executor_t){0};
    blocks = lz4_block_service_add(&e, stack, sizeof(stack), LZ4_BLOCK_DECODE,
                                   1, 4096, 4096);
    repeat = (lz4_block_job_t){ .source = encoded, .source_bytes = packed_size,
        .destination = output, .destination_bytes = 4096,
        .consume = consume, .data = &repeat };
    assert(blocks && !lz4_block_submit(blocks, &repeat));
    run_blocks(&e, 32);
    assert(consumed == 32);
    yield_observer = NULL;

    /* Compressed input overlaps the tail of the output. The service takes
       the exact raw size, not the allocation including the codec margin. */
    uint8_t in_place[LZ4_DECOMPRESS_INPLACE_BUFFER_SIZE(4096)];
    assert(packed_size < 4096 && packed_size > sizeof(in_place) - 4096);
    uint8_t *tail = in_place + sizeof(in_place) - packed_size;
    memcpy(tail, encoded, packed_size);
    e = (fiber_service_executor_t){0};
    blocks = lz4_block_service_add(&e, stack, sizeof(stack), LZ4_BLOCK_DECODE,
                                   1, 4096, 0);
    lz4_block_job_t overlap = { .source = tail, .source_bytes = packed_size,
        .destination = in_place, .destination_bytes = 4096 };
    assert(blocks && !lz4_block_submit(blocks, &overlap));
    run_blocks(&e, 1);
    assert(lz4_block_poll(&overlap, NULL) == 1 && !memcmp(in_place, plain, 4096));

    e = (fiber_service_executor_t){0};
    e.service.stop_after = 2;
    blocks = lz4_block_service_add(&e, stack, sizeof(stack), LZ4_BLOCK_ENCODE,
                                   3, 4096, 0);
    lz4_block_job_t cancelled = other, pending = other;
    assert(blocks && !lz4_block_submit(blocks, &other));
    assert(!lz4_block_submit(blocks, &cancelled));
    assert(!lz4_block_cancel(&cancelled) && !lz4_block_poll(&cancelled, NULL));
    assert(!lz4_block_submit(blocks, &pending));
    run_blocks(&e, 2);
    assert(lz4_block_poll(&other, NULL) < 0 && errno == ENOSPC);
    assert(lz4_block_poll(&cancelled, NULL) < 0 && errno == ECANCELED);
    assert(lz4_block_poll(&pending, NULL) < 0 && errno == ECANCELED);

    e = (fiber_service_executor_t){0};
    blocks = lz4_block_service_add(&e, stack, sizeof(stack), LZ4_BLOCK_DECODE,
                                   2, 4096, 0);
    assert(blocks && lz4_block_submit(blocks, &repeat) < 0 && errno == EFBIG);
    repeat.destination = output;
    repeat.destination_bytes = 4097;
    assert(lz4_block_submit(blocks, &repeat) < 0 && errno == EFBIG);
    repeat.destination_bytes = 4095;
    assert(!lz4_block_submit(blocks, &repeat));
    other.source = encoded;
    other.source_bytes = packed_size - 1;
    other.destination_bytes = 4096;
    other.destination = output + 4096;
    assert(!lz4_block_submit(blocks, &other));
    run_blocks(&e, 2);
    assert(lz4_block_poll(&repeat, NULL) < 0 && errno == EILSEQ);
    assert(lz4_block_poll(&other, NULL) < 0 && errno == EILSEQ);
    assert(consumed == 32);

    e = (fiber_service_executor_t){0};
    blocks = lz4_block_service_add(&e, stack, sizeof(stack), LZ4_BLOCK_ENCODE,
                                   1, 512, 0);
    repeat = (lz4_block_job_t){ .source = plain, .source_bytes = 256,
        .destination = encoded, .destination_bytes = sizeof(encoded) };
    assert(blocks && !lz4_block_submit(blocks, &repeat));
    yield_observer = small_block;
    run_blocks(&e, 256);
    yield_observer = NULL;

    /* Executor torn down before first dispatch. */
    e = (fiber_service_executor_t){0};
    blocks = lz4_block_service_add(&e, stack, sizeof(stack), LZ4_BLOCK_DECODE,
                                   1, 4096, 0);
    assert(blocks && !lz4_block_submit(blocks, &other));
    assert(!lz4_block_service_destroy(blocks));
    assert(lz4_block_poll(&other, NULL) < 0 && errno == ECANCELED);
    assert(!test_alloc_live);
    puts("LZ4 Block workspace reuse, cancellation and bounds passed");
}
