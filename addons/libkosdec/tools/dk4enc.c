/* Copyright (C) 2026 Joseph Black
 * Host DK4 encoder. Keep the least-error paths through the decoder's
 * predictor/index states, then trace back the winning channel nibbles.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../libDuck/src/quantizer.h"
enum { N = 1600, K = 8 };
typedef struct {
    channel_t c;
    long long cost;
    int prev, code;
} path;
static path trellis[N][K];
static int16_t pcm[2 * N];
static uint8_t data[N + 7];
static void encode(int ch) {
    int start = pcm[ch];
    data[4 * ch] = (uint8_t)start;
    data[4 * ch + 1] = (uint8_t)((uint16_t)start >> 8);
    int count = K;
    int first = abs(pcm[ch + 2] - start), base = 0;
    while(base < 88 && scale[base] * 3 / 2 < first)
        ++base;
    for(int j = 0; j < K; ++j) {
        int index = base + j - (base < 3 ? base : 3);
        if(index > 88)
            index = 88;
        trellis[0][j] = (path){{start, index}, 0, -1, 0};
    }
    for(int i = 1; i < N; i++) {
        int goal = pcm[i * 2 + ch], next = 0;
        path *t = trellis[i];
        for(int j = 0; j < count; ++j) {
            path a = trellis[i - 1][j];
            int d = goal - a.c.sample;
            int m = abs(d) * 4 / scale[a.c.index];
            if(m > 7)
                m = 7;
            int lo = m > 1 ? m - 1 : 0, hi = m < 6 ? m + 2 : 7;
            for(int k = lo; k <= hi + 1; k++) {
                path b = a;
                b.prev = j;
                b.code = k > hi ? (d >= 0 ? 8 : 0) : (k | (d < 0 ? 8 : 0));
                long long err = expand(&b.c, b.code) - goal;
                b.cost += err * err;
                if(next == K && t[next - 1].cost <= b.cost)
                    continue;
                /* Merge equivalent states before keeping the best K. */
                int pos = next;
                for(int u = 0; u < next; u++)
                    if(t[u].c.index == b.c.index && t[u].c.sample == b.c.sample) {
                        pos = u;
                        break;
                    }
                if(pos < next && t[pos].cost <= b.cost)
                    continue;
                if(pos == next && next < K)
                    next++;
                if(pos == K)
                    pos--;
                while(pos && t[pos - 1].cost > b.cost) {
                    t[pos] = t[pos - 1];
                    pos--;
                }
                t[pos] = b;
            }
        }
        count = next;
    }
    int j = 0;
    for(int i = N - 1; i > 0; i--) {
        path a = trellis[i][j];
        data[7 + i] |= a.code << (ch ? 0 : 4);
        j = a.prev;
    }
    data[4 * ch + 2] = trellis[0][j].c.index;
}

/* DK3 codes two full-rate mid samples around one half-rate side update.
   Match the decoder's interpolated side and narrowing instead of clipping
   the mid/side predictors as DK4 does. */
static unsigned nearest(channel_t *ch, int left, int right, int side) {
    long long best = -1;
    unsigned code = 0;
    channel_t winner = *ch;
    for(unsigned i = 0; i < 16; ++i) {
        channel_t next = *ch;
        int value = ch->sample + delta(&next, i);
        if(value < -32768 || value > 32767)
            continue;
        int l = (int16_t)(value + side) - left;
        int r = (int16_t)(value - side) - right;
        long long cost = (long long)l*l + (long long)r*r;
        if(best < 0 || cost < best) {
            best = cost;
            code = i;
            next.sample = (int16_t)value;
            winner = next;
        }
    }
    *ch = winner;
    return code;
}

static void encode_dk3(void) {
    channel_t mid = {(pcm[0] + pcm[1]) / 2, 0};
    channel_t side = {(pcm[0] - pcm[1]) / 2, 0};
    data[2] = 48000 & 255;
    data[3] = 48000 >> 8;
    data[10] = (uint8_t)mid.sample;
    data[11] = (uint16_t)mid.sample >> 8;
    data[12] = (uint8_t)side.sample;
    data[13] = (uint16_t)side.sample >> 8;
    for(int i = 0, nibble = 0; i < 2*N; i += 4) {
        int previous = side.sample;
        int target = (pcm[i+2] - pcm[i+3]) / 2;
        unsigned d = nearest(&side, target, target, 0);
        int interpolated = (previous + side.sample) >> 1;
        unsigned a = nearest(&mid, pcm[i], pcm[i+1], interpolated);
        unsigned b = nearest(&mid, pcm[i+2], pcm[i+3], side.sample);
        unsigned codes = a | (d << 4) | (b << 8);
        for(int k = 0; k < 3; ++k, ++nibble, codes >>= 4)
            data[16 + nibble / 2] |= (codes & 15) << (4 * (nibble & 1));
    }
}

int main(int argc, char **argv) {
    int dk3 = argc == 4 && !strcmp(argv[1], "--dk3");
    if(dk3) {
        ++argv;
        --argc;
    }
    size_t block_bytes = dk3 ? 16 + N*3/4 : sizeof(data);
    if(argc != 3) {
        fprintf(stderr, "usage: dk4enc [--dk3] stereo.s16le output\n");
        return 1;
    }
    FILE *in = fopen(argv[1], "rb");
    if(!in) {
        perror(argv[1]);
        return 1;
    }
    uint8_t raw[4 * N];
    FILE *out = NULL;
    size_t blocks = 0, bytes;
    while((bytes = fread(raw, 1, sizeof(raw), in)) == sizeof(raw)) {
        if(!out) {
            out = fopen(argv[2], "wbx");
            if(!out) {
                perror(argv[2]);
                fclose(in);
                return 1;
            }
        }
        for(int i = 0; i < 2 * N; i++) {
            int sample = raw[2 * i] | (raw[2 * i + 1] << 8);
            pcm[i] = (int16_t)(sample >= 32768 ? sample - 65536 : sample);
        }
        memset(data, 0, sizeof(data));
        if(dk3)
            encode_dk3();
        else {
            encode(0);
            encode(1);
        }
        if(fwrite(data, 1, block_bytes, out) != block_bytes)
            break;
        ++blocks;
    }
    int failed = !blocks || bytes || ferror(in);
    if(fclose(in))
        failed = 1;
    if(out && fclose(out))
        failed = 1;
    if(failed) {
        fprintf(stderr, "Duck: expected whole 1600-frame stereo blocks and writable output\n");
        if(out)
            remove(argv[2]);
        return 1;
    }
    printf("%zu DK%d blocks\n", blocks, dk3 ? 3 : 4);
    return 0;
}
