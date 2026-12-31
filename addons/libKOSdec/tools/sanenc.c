/* Copyright (C) 2026 Joseph Black */
/* Host-side SAN authoring. Output frames use the hardware converter's
   macroblock order and the PVR's byte-addressed PAL8 twiddle. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <kosdec/san.h>

#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_PNG
#define STBI_ONLY_BMP
#define STBI_MAX_DIMENSIONS 1024
#include <stb_image.h>

static void store32(uint8_t *p, uint32_t v) {
    for(unsigned i = 0; i < 4; ++i)
        p[i] = (uint8_t)(v >> (8*i));
}

static unsigned extent(unsigned value) {
    unsigned n = 16;
    while(n < value)
        n *= 2;
    return n;
}

static unsigned spread(unsigned x) {
    x = (x | x << 8) & 0x00ff00ff;
    x = (x | x << 4) & 0x0f0f0f0f;
    x = (x | x << 2) & 0x33333333;
    return (x | x << 1) & 0x55555555;
}

static uint8_t chroma(int value) {
    /* Four full-range samples, add half a unit before quantizing. */
    int c = (value + 128*1024 + 512) / 1024;
    return (uint8_t)(c > 255 ? 255 : c);
}

static void convert(const uint8_t *src, unsigned w, unsigned h, uint8_t *dst, uint8_t *mask) {
    const unsigned pitch = extent(w), rows = extent(h);
    const unsigned side = pitch < rows ? pitch : rows;
    for(unsigned y = 0; y < h; y += 16) {
        for(unsigned x = 0; x < w; x += 16, dst += 384) {
            for(unsigned cy = 0; cy < 8; ++cy) {
                for(unsigned cx = 0; cx < 8; ++cx) {
                    int u = 0, v = 0;
                    for(unsigned i = 0; i < 4; ++i) {
                        unsigned dx = cx*2 + (i&1), dy = cy*2 + (i>>1);
                        unsigned px = x + dx, py = y + dy;
                        const uint8_t *p = src + 4*(py*w + px);
                        int a = mask ? p[3] : 255;
                        if(mask) {
                            unsigned base = (px/side + py/side)*side*side;
                            mask[base + 2*spread(px%side) + spread(py%side)] = (uint8_t)a;
                        }
                        int r = (p[0]*a + 127)/255, g = (p[1]*a + 127)/255;
                        int b = (p[2]*a + 127)/255;
                        unsigned tile = (dy/8)*2 + dx/8;
                        dst[128 + tile*64 + (dy%8)*8 + dx%8] =
                            (uint8_t)((77*r + 150*g + 29*b + 128)/256);
                        u += -43*r - 85*g + 128*b;
                        v += 128*r - 107*g - 21*b;
                    }
                    dst[cy*8 + cx] = chroma(u);
                    dst[64 + cy*8 + cx] = chroma(v);
                }
            }
        }
    }
}

static int encode(FILE *out, unsigned mode, int count, char **paths) {
    uint8_t header[64] = {0};
    memcpy(header, "SAN ", 4);
    store32(header+4, 56);
    memcpy(header+8, "YU0M", 4);
    store32(header+12, count);
    store32(header+36, 1u | mode << 16);
    memcpy(header+56, "DATA", 4);
    unsigned w = 0, h = 0, color = 0, mask = 0;
    uint8_t *data = NULL;
    int ok = 0;
    for(int i = 0; i < count; ++i) {
        int width, height, channels;
        uint8_t *pixels = stbi_load(paths[i], &width, &height, &channels, 4);
        if(!pixels) {
            fprintf(stderr, "Cannot read %s as PNG or BMP\n", paths[i]);
            break;
        }
        if(!i) {
            w = (unsigned)width;
            h = (unsigned)height;
            color = w*h*3/2;
            mask = mode == KOSDEC_SAN_ALPHA256 ? extent(w)*extent(h) : 0;
            uint64_t payload = (uint64_t)(color + mask)*count;
            if(!w || !h || w > 1024 || h > 1024 || ((w | h) & 15) ||
               ((w != extent(w) || h != extent(h)) && ((w & 31) || w > 992)) ||
               payload > UINT32_MAX - 64) {
                fprintf(stderr, "Unsupported surface dimensions or animation size\n");
                stbi_image_free(pixels);
                break;
            }
            store32(header+16, w);
            store32(header+20, h);
            store32(header+24, color+mask);
            store32(header+28, color);
            store32(header+32, mask);
            store32(header+60, (uint32_t)payload);
            data = calloc(1, color + mask);
            if(!data || fwrite(header, 1, 64, out) != 64) {
                stbi_image_free(pixels);
                break;
            }
        }
        if((unsigned)width != w || (unsigned)height != h ||
           (mask && channels != 4 && channels != 2)) {
            fprintf(stderr, "Check dimensions and alpha channel in %s\n", paths[i]);
            stbi_image_free(pixels);
            break;
        }
        convert(pixels, w, h, data, mask ? data+color : NULL);
        stbi_image_free(pixels);
        if(fwrite(data, 1, color + mask, out) != color + mask)
            break;
        ok = i + 1 == count;
    }
    free(data);
    return ok;
}

int main(int argc, char **argv) {
    unsigned mode = UINT32_MAX;
    if(argc >= 4) {
        if(!strcmp(argv[1], "opaque")) mode = KOSDEC_SAN_OPAQUE;
        if(!strcmp(argv[1], "translucent")) mode = KOSDEC_SAN_TRANSLUCENT;
        if(!strcmp(argv[1], "add")) mode = KOSDEC_SAN_ADDITIVE;
        if(!strcmp(argv[1], "alpha")) mode = KOSDEC_SAN_ALPHA256;
    }
    if(mode == UINT32_MAX) {
        fprintf(stderr, "usage: sanenc opaque|translucent|add|alpha NEW.san FRAME.png ...\n");
        return 2;
    }
    FILE *out = fopen(argv[2], "wbx");
    if(!out) {
        perror(argv[2]);
        return 1;
    }
    int ok = encode(out, mode, argc-3, argv+3);
    if(fclose(out) || !ok) {
        remove(argv[2]);
        return 1;
    }
    return 0;
}
