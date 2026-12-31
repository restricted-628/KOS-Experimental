/* Copyright (C) 2026 Joseph Black */
/* Copy complete Layer II frames at authoring time. */
#include <kosdec/mp2.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int import(FILE *src, FILE *dst) {
    uint8_t data[KOSDEC_MP2_MAX_FRAME_BYTES];
    uint64_t count = 0;
    for(;;) {
        size_t n = fread(data, 1, 4, src);
        if(!n && feof(src))
            return count ? 0 : -1;
        if(n != 4)
            return -1;
        if(!memcmp(data, "VITE", 4)) {
            /* One known 280-byte trailer. Only accept at a frame boundary
               with a matching frame count, signature and exact EOF. */
            static const uint8_t tag[] = {'C',' ','S','t',13,12,2,0};
            if(!count || fread(data + 4, 1, 276, src) != 276 ||
               memcmp(data + 4, tag, sizeof(tag)) || fgetc(src) != EOF)
                return -1;
            uint32_t frames = data[12] | data[13] << 8 | data[14] << 16 |
                              (uint32_t)data[15] << 24;
            return frames == count ? 0 : -1;
        }
        struct kosdec_mp2_frame frame;
        if(kosdec_mp2_probe(data, 4, &frame) != KOSDEC_MP2_OK ||
           fread(data + 4, 1, frame.bytes - 4, src) != frame.bytes - 4 ||
           fwrite(data, 1, frame.bytes, dst) != frame.bytes)
            return -1;
        ++count;
    }
}

int main(int argc, char **argv) {
    if(argc != 3) {
        fputs("usage: mp2import INPUT NEW_OUTPUT\n", stderr);
        return 2;
    }
    FILE *src = fopen(argv[1], "rb");
    if(!src) {
        perror(argv[1]);
        return 1;
    }
    FILE *dst = fopen(argv[2], "wbx");
    if(!dst) {
        perror(argv[2]);
        fclose(src);
        return 1;
    }
    int failed = import(src, dst) || ferror(src);
    if(fclose(src)) failed = 1;
    if(fclose(dst)) failed = 1;
    if(failed) {
        remove(argv[2]);
        fputs("mp2import failed. Check frame boundaries, trailer and output space.\n", stderr);
    }
    return failed;
}
