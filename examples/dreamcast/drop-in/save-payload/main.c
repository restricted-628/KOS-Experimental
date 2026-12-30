/* A VMU package round trip in RAM. No device is opened or overwritten. */
#include <kos.h>
#include <kos/vmu_lz4.h>

KOS_INIT_FLAGS(INIT_DEFAULT);

#define SAVE_ID "KOS-PROGRESS"

/* One byte per level. The app ID and version identify this save format. */
static const uint8_t progress[1025] = {1, 3, 3, 2, 1};
static uint8_t restored[sizeof(progress)];

static int make_save(uint8_t **image, int *length) {
    vmu_pkg_t pkg = {
        .app_id = SAVE_ID, .desc_short = "Progress", .desc_long = "Level ratings"
    };
    size_t capacity = vmu_lz4_bound(sizeof(progress));
    uint8_t *encoded = capacity ? malloc(capacity) : NULL;
    if(!encoded)
        return -1;

    int rc = vmu_lz4_pack(&pkg, progress, sizeof(progress), encoded, capacity);
    if(!rc)
        rc = vmu_pkg_build(&pkg, image, length);
    free(encoded);  /* The package builder copied the compressed payload. */
    return rc;
}

static int read_save(uint8_t *image, size_t length) {
    vmu_pkg_t pkg;
    if(vmu_pkg_parse(image, length, &pkg) || strcmp(pkg.app_id, SAVE_ID))
        return -1;
    /* The parsed payload borrows image until unpack returns. */
    if(vmu_lz4_unpack(&pkg, restored, sizeof(restored)))
        return -1;
    return restored[0] == 1 ? 0 : -1;
}

int main(void) {
    uint8_t *image = NULL;
    int length;
    if(make_save(&image, &length)) {
        puts("Could not build save");
        return 1;
    }

    int failed = read_save(image, length) ||
                 memcmp(progress, restored, sizeof(progress));
    free(image);
    if(failed) {
        puts("Save verification failed");
        return 1;
    }
    printf("Restored %zu bytes from a %d-byte package (VMU blocks: %d)\n",
           sizeof(progress), length, (length + 511) / 512);
    return 0;
}
