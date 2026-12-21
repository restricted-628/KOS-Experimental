/* KallistiOS ##version##
   A save payload is one standard checksummed LZ4 Frame. */
#include <kos/vmu_lz4.h>
#define LZ4F_STATIC_LINKING_ONLY
#include "lz4_frame_internal.h"
#include <limits.h>
#include <errno.h>

static LZ4F_preferences_t profile(size_t bytes) {
    LZ4F_preferences_t prefs = LZ4F_INIT_PREFERENCES;
    prefs.frameInfo.blockSizeID = LZ4F_max64KB;
    prefs.frameInfo.blockMode = LZ4F_blockIndependent;
    prefs.frameInfo.contentSize = bytes;
    prefs.frameInfo.contentChecksumFlag = LZ4F_contentChecksumEnabled;
    return prefs;
}

size_t vmu_lz4_bound(size_t bytes) {
    if(!bytes || bytes > INT_MAX) {
        errno = EINVAL;
        return 0;
    }
    LZ4F_preferences_t prefs = profile(bytes);
    size_t capacity = LZ4F_compressFrameBound(bytes, &prefs);
    if(LZ4F_isError(capacity) || capacity > INT_MAX) {
        errno = EOVERFLOW;
        return 0;
    }
    return capacity;
}

int vmu_lz4_pack(vmu_pkg_t *pkg, const void *data, size_t bytes,
                 void *encoded, size_t capacity) {
    if(!pkg || !data || !bytes || bytes > INT_MAX || !encoded || !capacity ||
       ranges_overlap(data, bytes, pkg, sizeof(*pkg)) ||
       ranges_overlap(encoded, capacity, data, bytes) ||
       ranges_overlap(encoded, capacity, pkg, sizeof(*pkg))) {
        errno = EINVAL;
        return -1;
    }

    LZ4F_preferences_t prefs = profile(bytes);
    size_t n = LZ4F_compressFrame(encoded, capacity, data, bytes, &prefs);
    if(LZ4F_isError(n)) {
        LZ4F_errorCodes error = LZ4F_getErrorCode(n);
        errno = error == LZ4F_ERROR_dstCapacity_tooSmall ? ENOSPC :
                error == LZ4F_ERROR_allocation_failed ? ENOMEM : EIO;
        return -1;
    }
    if(n > INT_MAX) {
        errno = EOVERFLOW;
        return -1;
    }
    pkg->data = encoded;
    pkg->data_len = (int)n;
    return 0;
}

int vmu_lz4_unpack(const vmu_pkg_t *pkg, void *data, size_t bytes) {
    if(!pkg || !data || !bytes || bytes > INT_MAX || !pkg->data || pkg->data_len <= 0 ||
       ranges_overlap(data, bytes, pkg->data, pkg->data_len) ||
       ranges_overlap(data, bytes, pkg, sizeof(*pkg))) {
        errno = EINVAL;
        return -1;
    }

    LZ4F_dctx *ctx;
    if(LZ4F_isError(LZ4F_createDecompressionContext(&ctx, LZ4F_VERSION))) {
        errno = ENOMEM;
        return -1;
    }
    LZ4F_frameInfo_t info = LZ4F_INIT_FRAMEINFO;
    size_t offset = pkg->data_len;
    size_t rc = LZ4F_getFrameInfo(ctx, &info, pkg->data, &offset);
    LZ4F_freeDecompressionContext(ctx);
    if(LZ4F_isError(rc) || !rc || info.frameType != LZ4F_frame ||
       info.blockSizeID != LZ4F_max64KB || info.blockMode != LZ4F_blockIndependent ||
       info.contentSize != bytes || info.dictID || !info.contentChecksumFlag) {
        errno = EILSEQ;
        return -1;
    }
    return kos_lz4_decode_blocks(pkg->data + offset, pkg->data_len - offset,
                                 data, bytes, 65536, &info);
}
