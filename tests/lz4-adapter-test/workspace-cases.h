/* Runtime allocation accounting uses the same allocator as the service tests. */
#include <kos/vmu_lz4.h>

static void workspace_cases(void) {
    static uint32_t scratch[131076 / 4 + 2];
    static uint8_t destinations[8][100];
    pvr_chunk_asset_lz4_job_t *jobs[8];
    fiber_service_executor_t executor = {0}, other = {0};
    uint8_t stack[64], stack2[64];
    void *arena = scratch + 1;
    size_t size = KOS_ASSET_CHECKS ? sizeof(scratch) - 8 : 65536u;
    pvr_chunk_asset_section_t section = fixture(100, false);
    scratch[0] = scratch[size / 4 + 1] = 0x12345678;

    assert(!pvr_chunk_asset_lz4_state_create_with_scratch(
        &section, output, 100, NULL, NULL, arena, size - 1) && errno == EFBIG);
    assert(!pvr_chunk_asset_lz4_state_create_with_scratch(
        &section, output, 100, NULL, NULL, output, size) && errno == EINVAL);
    assert(!pvr_chunk_asset_lz4_state_create_with_scratch(
        &section, output, 100, NULL, NULL, (uint8_t *)arena + 1, size) && errno == EINVAL);
    assert(!pvr_chunk_asset_lz4_service_create_with_scratch(
        &executor, arena, size, 8, 7, arena, size) && errno == EINVAL);
    pvr_chunk_asset_lz4_service_t *service = pvr_chunk_asset_lz4_service_create_with_scratch(
        &executor, stack, sizeof(stack), 8, 7, arena, size);
    pvr_chunk_asset_lz4_service_t *foreign = pvr_chunk_asset_lz4_service_create(
        &other, stack2, sizeof(stack2), 1, 7);
    assert(service && foreign);
    service->entry_started = foreign->entry_started = true;
    memset(arena, 0xa5, size);
    test_alloc_calls = 0;
    for(unsigned i = 0; i < 8; ++i) {
        jobs[i] = pvr_chunk_asset_lz4_job_create_for_service(
            service, &section, destinations[i], 100, NULL, NULL, NULL, NULL);
        assert(jobs[i]);
        assert(pvr_chunk_asset_lz4_service_submit(foreign, jobs[i]) < 0 && errno == EINVAL);
        assert(!pvr_chunk_asset_lz4_service_submit(service, jobs[i]));
    }
    assert(test_alloc_calls == (KOS_ASSET_CHECKS ? 24u : 16u));
    size_t metadata = 0;
    for(size_t i = 0; i < test_alloc_calls; ++i) {
        assert(test_alloc_sizes[i] < 1024);
        metadata += test_alloc_sizes[i];
    }
    for(size_t i = 0; i < size; ++i)
        assert(((uint8_t *)arena)[i] == 0xa5);
    test_alloc_fail_at = test_alloc_calls + 1;
    executor.service.entry(&executor.service, executor.service.data);
    assert(test_alloc_calls == (KOS_ASSET_CHECKS ? 24u : 16u));
    test_alloc_fail_at = 0;
    for(unsigned i = 0; i < 8; ++i) {
        assert(!memcmp(destinations[i], plain, 100));
        assert(!pvr_chunk_asset_lz4_job_destroy(jobs[i]));
    }
    assert(scratch[0] == 0x12345678 && scratch[size / 4 + 1] == 0x12345678);
    assert(!pvr_chunk_asset_lz4_service_destroy(service));
    other.service.entry(&other.service, other.service.data);
    assert(!pvr_chunk_asset_lz4_service_destroy(foreign));
    assert(!test_alloc_live);
    printf("8 Frame jobs: %zu metadata bytes, %zu shared scratch bytes\n", metadata, size);

    test_alloc_calls = 0;
    assert(!pvr_chunk_asset_lz4_decode_direct(&section, output, 100, NULL));
    assert((KOS_ASSET_CHECKS ? test_alloc_calls == 1 && test_alloc_sizes[0] < 1024 :
                               !test_alloc_calls) && !test_alloc_live);
    section.decoded_crc32 ^= 1;
    assert((pvr_chunk_asset_lz4_decode_direct(&section, output, 100, NULL) < 0) ==
           KOS_ASSET_CHECKS);
    if(KOS_ASSET_CHECKS) assert(errno == EILSEQ);

    vmu_pkg_t pkg = {0};
    size_t n = 90000;
    fixture(n, false);
    assert(vmu_lz4_bound(n) <= sizeof(encoded));
    assert(vmu_lz4_pack(&pkg, plain, n, encoded, 3) < 0 && errno == ENOSPC);
    assert(!pkg.data && !pkg.data_len);
    assert(!vmu_lz4_pack(&pkg, plain, n, encoded + 1, sizeof(encoded) - 1));
    assert(pkg.data_len > 0 && pkg.data_len < (int)n);
    assert(!vmu_lz4_unpack(&pkg, output + 1, n) && !memcmp(output + 1, plain, n));
    assert(vmu_lz4_unpack(&pkg, output, n + 1) < 0 && errno == EILSEQ);
    assert(vmu_lz4_unpack(&pkg, encoded, n) < 0 && errno == EINVAL);
    ++pkg.data_len;
    assert(vmu_lz4_unpack(&pkg, output, n) < 0 && errno == EILSEQ);
    pkg.data_len -= 2;
    assert(vmu_lz4_unpack(&pkg, output, n) < 0 && errno == EILSEQ);
    ++pkg.data_len;
    encoded[pkg.data_len] ^= 1;
    assert(vmu_lz4_unpack(&pkg, output, n) < 0 && errno == EILSEQ);
    assert(!test_alloc_live);
    puts("LZ4 save payload size, overlap and integrity checks passed");
}
