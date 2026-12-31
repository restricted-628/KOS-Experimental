/* Exercise both SFD video codecs with fragmented PES input. */
#include "../src/mpeg_internal.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static _Alignas(32) uint8_t state[8192], pictures[480 * 336 * 9 / 2], coded[98304];
static uint8_t reference[480 * 336 * 3 / 2];

static int decode(const uint8_t *bytes, size_t length, FILE *raw) {
    struct kosdec_sfd_demux demux;
    kosdec_sfd_demux_init(&demux);
    struct kosdec_sfd_mpeg_stream *s = kosdec_sfd_mpeg_stream_init_split(
        state, sizeof(state), pictures, sizeof(pictures), coded, sizeof(coded),
        KOSDEC_SFD_PICTURE_480X336);
    assert(s);
    unsigned frames = 0;
    size_t pos = 0, audio = 0;
    uint64_t error = 0;
    bool sealed = false;
    for(;;) {
        struct kosdec_sfd_mpeg_frame frame;
        int r = kosdec_sfd_mpeg_stream_pull(s, &frame);
        if(r == KOSDEC_SFD_MPEG_STREAM_DONE)
            break;
        if(r == KOSDEC_SFD_MPEG_STREAM_FRAME) {
            assert(raw && frame.timing.has_pts && frame.timing.pts == frames * 3000u);
            assert(fread(reference, 1, sizeof(reference), raw) == sizeof(reference));
            const uint8_t *planes[] = {frame.y, frame.cb, frame.cr};
            unsigned offset = 0;
            for(unsigned i = 0; i < 3; ++i)
                for(unsigned j = 0; j < (i ? 40320u : 161280u); ++j)
                    error += abs((int)planes[i][j] - reference[offset++]);
            assert(!kosdec_sfd_mpeg_stream_release(s));
            ++frames;
            continue;
        }
        if(r != KOSDEC_SFD_MPEG_STREAM_NEED_INPUT || sealed)
            return -1;
        size_t offer = pos < 64 ? 1 : 509, used;
        if(offer > length - pos)
            offer = length - pos;
        struct kosdec_sfd_packet packet;
        r = kosdec_sfd_demux_feed(&demux, bytes + pos, offer,
                                  pos + offer == length, &used, &packet);
        pos += used;
        if(r == KOSDEC_SFD_DEMUX_NEED_INPUT) {
            assert(used);
            continue;
        }
        if(r == KOSDEC_SFD_DEMUX_DONE) {
            sealed = true;
            if(kosdec_sfd_mpeg_stream_finish(s))
                return -1;
            continue;
        }
        if(r != KOSDEC_SFD_DEMUX_PACKET)
            return -1;
        if(packet.stream_id == 0xc0)
            audio += packet.bytes;
        else if(kosdec_sfd_private_mpeg_write_packet(s, &packet, &used) ||
                used != packet.bytes)
            return -1;
    }
    assert(frames == 120 && audio == 288 + 4000 * 36 + 18 && fgetc(raw) == EOF);
    double mae = (double)error / (frames * sizeof(reference));
    printf("SFD MPEG-%d %u pictures, %zu ADX bytes, mean absolute difference %.6f\n",
           demux.mpeg2 ? 2 : 1, frames, audio, mae);
    assert(mae < 0.5);
    return 0;
}

int main(int argc, char **argv) {
    assert(argc == 4);
    FILE *movie = fopen(argv[1], "rb"), *raw = fopen(argv[2], "rb");
    assert(movie && raw && !fseek(movie, 0, SEEK_END));
    long n = ftell(movie);
    assert(n > 128);
    rewind(movie);
    uint8_t *bytes = malloc(n);
    assert(bytes && fread(bytes, 1, n, movie) == (size_t)n);
    fclose(movie);
    assert(!decode(bytes, n, raw));
    fclose(raw);
    if(!strcmp(argv[3], "1")) {
        assert(!memcmp(bytes + 30, "SofdecStream", 12));
        free(bytes);
        return 0;
    }
    assert(!strcmp(argv[3], "2"));
    /* Reject an unknown version before decoding a picture. */
    assert(!memcmp(bytes + 30, "KOSdecM2\1", 9));
    bytes[38] = 2;
    assert(decode(bytes, n, NULL) < 0);
    bytes[38] = 1;
    size_t i = 0;
    while(i + 9 < (size_t)n && memcmp(bytes + i, "\0\0\1\xb5", 4))
        ++i;
    assert(i + 9 < (size_t)n);
    bytes[i + 5] &= ~8u; /* interlaced sequence */
    assert(decode(bytes, n, NULL) < 0);
    bytes[i + 5] |= 8u;
    while(i + 9 < (size_t)n &&
          (memcmp(bytes + i, "\0\0\1\xb5", 4) || bytes[i + 4] >> 4 != 8))
        ++i;
    assert(i + 9 < (size_t)n);
    bytes[i + 7] |= 8u; /* alternate intra VLC table */
    assert(decode(bytes, n, NULL) < 0);
    free(bytes);
    return 0;
}
