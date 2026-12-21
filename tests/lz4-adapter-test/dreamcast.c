/* Dreamcast LZ4 regression and timing probe. All packages stay in RAM. */
#include <kos.h>
#include <kos/pvr_chunk_asset_lz4.h>
#include <kos/vmu_lz4.h>
#include <lz4.h>
#include <errno.h>
#include <string.h>

KOS_INIT_FLAGS(INIT_IRQ | INIT_FS_NULL | INIT_NO_DCLOAD);

#define CHECK(expr) do { if(!(expr)) { \
    dbgio_printf("LZ4 RESULT FAIL line=%d errno=%d\n", __LINE__, errno); \
    return 1; } } while(0)

enum { BYTES = 98304, ROUNDS = 8 };
static uint8_t input[BYTES], encoded[BYTES + 1024], output[BYTES + 32];
static uint32_t arena[131076 / 4];

static unsigned elapsed_us(uint64_t start) {
    return (unsigned)((timer_ns_gettime64() - start) / 1000);
}

int main(void) {
    dbgio_dev_select("scif");
    dbgio_set_irq_usage(0);
    for(unsigned i = 0; i < BYTES; ++i)
        input[i] = (uint8_t)(i * 13 + i / 37);

    vmu_pkg_t pkg = {0}, parsed;
    uint8_t *package;
    int length;
    CHECK(vmu_lz4_bound(BYTES) <= sizeof(encoded) - 1);
    CHECK(!vmu_lz4_pack(&pkg, input, BYTES, encoded + 1, sizeof(encoded) - 1));
    CHECK(!vmu_pkg_build(&pkg, &package, &length));
    CHECK(!vmu_pkg_parse(package, length, &parsed));
    CHECK(!vmu_lz4_unpack(&parsed, output + 1, BYTES));
    CHECK(!memcmp(input, output + 1, BYTES));
    free(package);
    dbgio_printf("LZ4 save=%d package=%d\n", pkg.data_len, length);

    pvr_chunk_asset_section_t section = {
        .codec = PVR_CHUNK_ASSET_CODEC_LZ4_FRAME,
        .stored_data = pkg.data, .stored_bytes = pkg.data_len,
        .decoded_bytes = BYTES, .decoded_crc32 = 0xd470d147u
    };
    pvr_chunk_asset_lz4_state_t *state = pvr_chunk_asset_lz4_state_create_with_scratch(
        &section, output + 3, BYTES, NULL, NULL, arena, sizeof(arena));
    CHECK(state);
    unsigned worst = 0;
    int rc;
    do {
        uint64_t start = timer_ns_gettime64();
        rc = pvr_chunk_asset_lz4_state_step(state, 4096);
        unsigned us = elapsed_us(start);
        if(us > worst)
            worst = us;
    } while(rc == PVR_CHUNK_ASSET_LZ4_MORE);
    CHECK(rc == PVR_CHUNK_ASSET_LZ4_COMPLETE && !memcmp(input, output + 3, BYTES));
    pvr_chunk_asset_lz4_state_destroy(state);
    dbgio_printf("LZ4 max step us=%u\n", worst);

    const pvr_chunk_asset_decoder_t paths[] = {
        pvr_chunk_asset_lz4_decode, pvr_chunk_asset_lz4_decode_direct
    };
    for(unsigned path = 0; path < 2; ++path) {
        uint64_t start = timer_ns_gettime64();
        for(unsigned i = 0; i < ROUNDS; ++i)
            CHECK(!paths[path](&section, output + i, BYTES, NULL));
        unsigned us = elapsed_us(start);
        CHECK(!memcmp(input, output + ROUNDS - 1, BYTES));
        dbgio_printf("LZ4 %s x%d us=%u\n", path ? "direct" : "frame", ROUNDS, us);
    }

    void *workspace = malloc(LZ4_sizeofState());
    CHECK(workspace);
    int n = LZ4_compress_fast_extState(workspace, (const char *)input,
        (char *)encoded + 1, BYTES, sizeof(encoded) - 1, 1);
    free(workspace);
    CHECK(n > 0);
    uint64_t start = timer_ns_gettime64();
    for(unsigned i = 0; i < 32; ++i)
        CHECK(LZ4_decompress_safe((const char *)encoded + 1, (char *)output + i,
                                  n, BYTES) == BYTES);
    unsigned us = elapsed_us(start);
    CHECK(!memcmp(input, output + 31, BYTES));
    dbgio_printf("LZ4 block x32 us=%u\n", us);
    dbgio_printf("LZ4 RESULT PASS\n");
    return 0;
}
