/* Copyright (C) 2026 Joseph Black */
/* Offline MPEG picture and multiplex traffic estimates for SFD authoring. */
#include <kosdec/sfd.h>
#include <inttypes.h>
#include <stdio.h>

struct survey {
    uint64_t bytes, audio[32], video, pictures, start, pending;
    uint64_t window[60], sum, peak_window, peak_picture;
    uint32_t prefix;
    unsigned width, height, rate, fps, header_left;
    bool have_picture, ended, mpeg2;
};

static const unsigned nominal[] = {0, 24, 24, 25, 30, 30, 50, 60, 60};

/* Include the sequence and GOP headers with the picture they introduce. */
static void close_picture(struct survey *s, uint64_t end) {
    uint64_t bytes = end - s->start;
    if(s->peak_picture < bytes)
        s->peak_picture = bytes;
    unsigned slot = s->pictures % s->fps;
    s->sum -= s->window[slot];
    s->window[slot] = bytes;
    s->sum += bytes;
    if(s->peak_window < s->sum)
        s->peak_window = s->sum;
    ++s->pictures;
    s->start = end;
}

/* Carry the elementary stream prefix across packet and input boundaries.
   An MPEG sequence starts with 12-bit width and height, aspect and rate. */
static bool video_span(struct survey *s, const uint8_t *p, size_t n) {
    for(size_t i = 0; i < n; ++i) {
        ++s->video;
        s->prefix = (s->prefix << 8) | p[i];
        if(s->header_left) {
            if(--s->header_left)
                continue;
            unsigned width = s->prefix >> 20, height = (s->prefix >> 8) & 4095;
            unsigned rate = s->prefix & 15;
            if(!width || !height || !rate || rate > 8 ||
               (s->rate && (width != s->width || height != s->height || rate != s->rate)))
                return false;
            s->width = width;
            s->height = height;
            s->rate = rate;
            s->fps = nominal[rate];
            s->prefix = UINT32_MAX;
            continue;
        }
        if(s->prefix == 0x1b3 || s->prefix == 0x1b8) {
            if(s->ended)
                return false;
            if(!s->pending)
                s->pending = s->video - 4;
            if(s->prefix == 0x1b3)
                s->header_left = 4;
        } else if(s->prefix == 0x100) {
            if(!s->rate || s->ended)
                return false;
            if(s->have_picture)
                close_picture(s, s->pending ? s->pending : s->video - 4);
            s->have_picture = true;
            s->pending = 0;
        } else if(s->prefix == 0x1b7) {
            s->ended = true;
        }
    }
    return true;
}

static bool measure(FILE *file, struct survey *s) {
    struct kosdec_sfd_demux demux;
    kosdec_sfd_demux_init(&demux);
    uint8_t input[32768];
    for(;;) {
        size_t bytes = fread(input, 1, sizeof(input), file), pos = 0;
        if(ferror(file))
            return false;
        s->bytes += bytes;
        for(;;) {
            struct kosdec_sfd_packet packet;
            size_t used;
            int r = kosdec_sfd_demux_feed(&demux, input + pos, bytes - pos,
                                           feof(file), &used, &packet);
            pos += used;
            if(r == KOSDEC_SFD_DEMUX_DONE) {
                if(!s->ended || !s->have_picture || s->header_left)
                    return false;
                close_picture(s, s->video);
                return true;
            }
            if(r == KOSDEC_SFD_DEMUX_NEED_INPUT)
                break;
            if(r != KOSDEC_SFD_DEMUX_PACKET)
                return false;
            if(packet.stream_id == 0xe0) {
                s->mpeg2 = packet.mpeg2;
                if(!video_span(s, packet.data, packet.bytes))
                    return false;
            } else {
                s->audio[packet.stream_id - 0xc0] += packet.bytes;
            }
        }
    }
}

static void report(const char *name, const struct survey *s) {
    double fps = s->fps;
    if(s->rate == 1 || s->rate == 4 || s->rate == 7)
        fps *= 1000.0 / 1001.0;
    double seconds = s->pictures / fps;
    uint64_t count = s->pictures < s->fps ? s->pictures : s->fps;
    printf("%s  MPEG-%u  %ux%u  %.3f fps  %" PRIu64 " pictures  %.3f s\n",
           name, s->mpeg2 ? 2u : 1u, s->width, s->height, fps, s->pictures, seconds);
    printf("  E0 video %.1f kbit/s  peak %" PRIu64 " pictures %.1f kbit/s"
           "  largest picture %" PRIu64 " bytes\n",
           s->video * 0.008 / seconds, count, s->peak_window * 0.008 * fps / count,
           s->peak_picture);
    uint64_t other = s->bytes - s->video;
    for(unsigned i = 0; i < 32; ++i) {
        if(s->audio[i]) {
            printf("  %02X audio %.1f kbit/s\n", 0xc0 + i, s->audio[i] * 0.008 / seconds);
            other -= s->audio[i];
        }
    }
    printf("  overhead %.1f kbit/s  total %.1f kbit/s  %.1f kB/s\n",
           other * 0.008 / seconds, s->bytes * 0.008 / seconds, s->bytes * 0.001 / seconds);
}

int main(int argc, char **argv) {
    if(argc < 2) {
        fprintf(stderr, "usage: sfdrate movie.sfd [...]\n");
        return 2;
    }
    int status = 0;
    for(int i = 1; i < argc; ++i) {
        FILE *file = fopen(argv[i], "rb");
        if(!file) {
            perror(argv[i]);
            status = 1;
            continue;
        }
        struct survey s = {.prefix = UINT32_MAX};
        if(measure(file, &s))
            report(argv[i], &s);
        else {
            fprintf(stderr, "%s: expected one complete, fixed-format SFD program\n", argv[i]);
            status = 1;
        }
        fclose(file);
    }
    return status;
}
