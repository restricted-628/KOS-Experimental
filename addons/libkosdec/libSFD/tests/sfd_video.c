/* Exercise both SFD video codecs with fragmented PES input. */
#include "../src/mpeg_internal.h"
#include "../src/present_internal.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static _Alignas(32) uint8_t state[8192], pictures[480 * 336 * 9 / 2], coded[98304];
static uint8_t reference[480 * 336 * 3 / 2];

enum { MAX_SLOTS = 4 };
static _Alignas(32) uint8_t queue[MAX_SLOTS * sizeof(reference) + 4096];
struct expected_picture {
    uint8_t bytes[sizeof(reference)];
    const uint8_t *source;
    bool exchanged;
};
static struct expected_picture expected[MAX_SLOTS];

static void check_output(struct kosdec_sfd_present *p, unsigned index, const struct expected_picture *pic) {
    struct kosdec_sfd_mpeg_frame out;
    assert(kosdec_sfd_present_pull(p, &out) == KOSDEC_SFD_PRESENT_FRAME);
    assert(out.index == index && (out.y == pic->source) == pic->exchanged);
    assert(!memcmp(out.y, pic->bytes, sizeof(pic->bytes)));
    assert(kosdec_sfd_present_release(p) == KOSDEC_SFD_PRESENT_OK);
}

static bool disposable[120];

static int decode(const uint8_t *bytes, size_t length, FILE *raw, bool late, unsigned slots) {
    struct kosdec_sfd_demux demux;
    kosdec_sfd_demux_init(&demux);
    struct kosdec_sfd_mpeg_stream *s = kosdec_sfd_mpeg_stream_init_split(
        state, sizeof(state), pictures, sizeof(pictures), coded, sizeof(coded),
        KOSDEC_SFD_PICTURE_480X336);
    assert(s);
    if(late)
        assert(kosdec_sfd_private_mpeg_set_adaptive_skip(s, true, 120 * 3000, 1, true));
    struct kosdec_sfd_present *p = kosdec_sfd_present_init_profile(queue, sizeof(queue), slots,
        KOSDEC_SFD_PICTURE_480X336);
    assert(p && kosdec_sfd_present_set_immediate(p));
    unsigned drained = 0, shared = 0;
    unsigned exchanges = 0, shown = 0, stamps = 0;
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
            if(!raw) {
                /* A malformed first B may follow one valid output. */
                assert(!frames && !kosdec_sfd_mpeg_stream_release(s));
                ++frames;
                continue;
            }
            assert(frame.timing.has_pts);
            while(late && shown < 120 && frame.timing.pts > shown * 3000u) {
                assert(disposable[shown++]);
                assert(!fseek(raw, sizeof(reference), SEEK_CUR));
            }
            assert(shown < 120 && frame.timing.pts == shown * 3000u);
            if(demux.mpeg2_b) {
                assert(frame.timing.has_dts);
                disposable[shown] = frame.timing.pts == frame.timing.dts;
            }
            assert(fread(reference, 1, sizeof(reference), raw) == sizeof(reference));
            const uint8_t *planes[] = {frame.y, frame.cb, frame.cr};
            unsigned offset = 0;
            for(unsigned i = 0; i < 3; ++i)
                for(unsigned j = 0; j < (i ? 40320u : 161280u); ++j)
                    error += abs((int)planes[i][j] - reference[offset++]);
            struct sfd_exchange exchange = sfd_mpeg_exchange(s, &frame);
            if(demux.mpeg2_b && exchange.planes)
                assert(!!exchange.hold == !disposable[shown]);
            ++shown;
            struct expected_picture *pic = &expected[frames % slots];
            if(frames - drained == slots) {
                /* A failed enqueue cannot change either owner's storage. */
                assert(sfd_present_stage_owned(p, &frame, exchange) == KOSDEC_SFD_PRESENT_FULL);
                assert(!exchange.planes || exchange.planes[0] == frame.y);
                assert(!exchange.hold || !*exchange.hold);
                check_output(p, drained++, pic);
            }
            memcpy(pic->bytes, frame.y, sizeof(pic->bytes));
            pic->source = frame.y;
            pic->exchanged = exchange.planes != NULL;
            assert(sfd_present_stage_owned(p, &frame, exchange) == KOSDEC_SFD_PRESENT_OK);
            if(exchange.planes) {
                if(exchange.hold) {
                    assert(exchange.planes[0] == frame.y && *exchange.hold);
                    assert((*exchange.hold)->pixels == frame.y && (*exchange.hold)->spare != frame.y);
                    ++shared;
                } else
                    assert(exchange.planes[0] != frame.y && !((uintptr_t)exchange.planes[0] & 31u));
                ++exchanges;
            }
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
        if(packet.stream_id == 0xe0 && !packet.offset && packet.has_pts) {
            if(demux.mpeg2_b) {
                uint64_t dts = ((uint64_t)stamps * 3000 - 3000) & ((UINT64_C(1) << 33) - 1);
                assert(packet.has_dts && packet.dts == dts);
            }
            ++stamps;
        }
        if(packet.stream_id == 0xc0)
            audio += packet.bytes;
        else if(kosdec_sfd_private_mpeg_write_packet(s, &packet, &used) ||
                used != packet.bytes)
            return -1;
    }
    assert(stamps == 120 && shown == 120);
    size_t skips = kosdec_sfd_private_mpeg_skipped_pictures(s);
    assert(frames + skips == 120 && (late ? skips > 0 : !skips));
    assert(audio == 288 + 4000 * 36 + 18 && fgetc(raw) == EOF);
    while(drained < frames) {
        check_output(p, drained, &expected[drained % slots]);
        ++drained;
    }
    assert(!expected[(frames - 1) % slots].exchanged);
    if(demux.mpeg2_b) {
        unsigned count = 0;
        for(unsigned i = 0; i < shown; ++i)
            count += disposable[i];
        /* With one B between references the late pass can skip every B. */
        assert(count && exchanges - shared + skips == count && shared);
    }
    assert(exchanges == (demux.mpeg2 ? frames - 1 : 0));
    double mae = (double)error / (frames * sizeof(reference));
    printf("SFD MPEG-%d%s %u pictures, %zu skipped, %zu ADX bytes, mean absolute difference %.6f\n",
           demux.mpeg2 ? 2 : 1, demux.mpeg2_b ? " I/P/B" : "", frames, skips, audio, mae);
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
    assert(!decode(bytes, n, raw, false, 1));
    bool bip = !strcmp(argv[3], "2b1") || !strcmp(argv[3], "2b2");
    if(bip) {
        rewind(raw);
        assert(!decode(bytes, n, raw, true, 1));
        /* Let the decoder retire the reference first as well. Subsequent
           writes must preserve every picture waiting in the presenter. */
        rewind(raw);
        assert(!decode(bytes, n, raw, false, MAX_SLOTS));
        rewind(raw);
        assert(!decode(bytes, n, raw, true, MAX_SLOTS));
    }
    fclose(raw);
    if(!strcmp(argv[3], "1")) {
        assert(!memcmp(bytes + 30, "SofdecStream", 12));
        free(bytes);
        return 0;
    }
    assert(bip || !strcmp(argv[3], "2"));
    /* Reject an unknown version before decoding a picture. */
    assert(!memcmp(bytes + 30, "KOSdecM2", 8) && bytes[38] == (bip ? 2 : 1));
    bytes[38] = 3;
    assert(decode(bytes, n, NULL, false, 1) < 0);
    if(bip) {
        bytes[38] = 1; /* I/P marker cannot authorize B pictures. */
        assert(decode(bytes, n, NULL, false, 1) < 0);
        bytes[38] = 2;
        size_t b = 0;
        while(b + 18 < (size_t)n &&
              (memcmp(bytes + b, "\0\0\1\0", 4) || ((bytes[b + 5] >> 3) & 7) != 3))
            ++b;
        assert(b + 18 < (size_t)n && !memcmp(bytes + b + 9, "\0\0\1\xb5", 4));
        uint8_t saved = bytes[b + 14];
        bytes[b + 14] &= 0xf0; /* zero backward horizontal f_code */
        assert(decode(bytes, n, NULL, false, 1) < 0);
        bytes[b + 14] = saved;
    }
    bytes[38] = bip ? 2 : 1;
    size_t i = 0;
    while(i + 9 < (size_t)n && memcmp(bytes + i, "\0\0\1\xb5", 4))
        ++i;
    assert(i + 9 < (size_t)n);
    bytes[i + 5] &= ~8u; /* interlaced sequence */
    assert(decode(bytes, n, NULL, false, 1) < 0);
    bytes[i + 5] |= 8u;
    while(i + 9 < (size_t)n &&
          (memcmp(bytes + i, "\0\0\1\xb5", 4) || bytes[i + 4] >> 4 != 8))
        ++i;
    assert(i + 9 < (size_t)n);
    bytes[i + 7] |= 8u; /* alternate intra VLC table */
    assert(decode(bytes, n, NULL, false, 1) < 0);
    free(bytes);
    return 0;
}
