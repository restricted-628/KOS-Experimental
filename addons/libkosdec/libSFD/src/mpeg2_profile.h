/* Copyright (C) 2026 Joseph Black
   KOSdec progressive MPEG-2 profile. Included only by picture_decoder.h. */
#ifndef KOSDEC_SFD_MPEG2_PROFILE_H
#define KOSDEC_SFD_MPEG2_PROFILE_H

/* Six bytes of sequence extension after the start code. Frame dimensions
   and rate come entirely from the base header. Only progressive 4:2:0. */
static void sfd_mpeg2_sequence(struct context *ctx, const uint8_t *p) {
    if(memcmp(p, "\0\0\1\xb5", 4) || (p[4] >> 4) != 1 ||
       (p[5] & 15) != 10 || (p[6] & 0xe0) || !(p[7] & 1) || (p[9] & 127))
        media_mpeg_fail(ctx, KOSDEC_SFD_MPEG_INVALID);
}

/* Restrict the coding extension to frame prediction, eight-bit DC,
   linear quantization, normal scan and the shared run/level table. */
static void sfd_mpeg2_picture(struct sfd_bits *header, unsigned type,
                             struct sfd_motion config[2]) {
    size_t offset = (header->position + 7) / 8;
    const uint8_t *p = header->bytes + offset;
    if(header->end / 8 - offset < 9 || memcmp(p, "\0\0\1\xb5", 4) ||
       (p[4] >> 4) != 8 || (p[6] & 15) != 3 || p[7] != 0x41 ||
       p[8] != 0x80 || type == SFD_B)
        media_mpeg_fail(header->context, KOSDEC_SFD_MPEG_INVALID);
    if(type == SFD_P) {
        unsigned horizontal = p[4] & 15, vertical = p[5] >> 4;
        if(!horizontal || horizontal > 7 || !vertical || vertical > 7 ||
           config[0].full_pixel || config[0].residual_bits != 6)
            media_mpeg_fail(header->context, KOSDEC_SFD_MPEG_INVALID);
        config[0].residual_bits = horizontal - 1;
        config[0].vertical_bits = vertical - 1;
    }
}

/* The linear quantizer is twice the slice code. Truncate magnitudes
   toward zero, saturate, then enforce odd parity on the complete block.
   Keep the MPEG-1 oddification tables out of this path. */
static __attribute__((noinline)) unsigned sfd_mpeg2_coefficients(
    struct sfd_slice *slice, float *coef, unsigned next, bool intra) {
    struct sfd_bits *bits = &slice->bits;
    const uint8_t *weights = intra ? slice->intra_weights : slice->inter_weights;
    int parity = (int)coef[0];
    for(;;) {
        unsigned run;
        int level;
        /* The short VLCs include the sign bit. Keep escapes, the tail
           and a tight work budget on the bounded scalar reader. */
        size_t pos = bits->position;
        if(bits->end - pos >= 9 &&
           bits->context->work_limit - bits->context->stats.work >= 2) {
            const uint8_t *p = bits->bytes + (pos >> 3);
            unsigned pair = ((unsigned)p[0] << 8) + p[1];
            unsigned prefix = (pair >> (7 - (pos & 7))) & 511;
            if(!next && prefix >= 256) {
                level = prefix & 128 ? -1 : 1;
                run = 0;
                bits->position += 2;
                bits->context->stats.work += 2;
                goto store;
            }
            if(prefix >= 16) {
                unsigned field = slice->signed_coeff[prefix];
                if(!field) {
                    bits->position += 2;
                    ++bits->context->stats.work;
                    break;
                }
                level = (int8_t)field;
                run = (field >> 8) & 15;
                bits->position += field >> 12;
                bits->context->stats.work += 2;
                goto store;
            }
        }
        int word;
        if(!next && sfd_take_one(bits))
            word = 1;
        else
            word = SFD_SYMBOL(bits, coeff);
        if(word < 0)
            media_mpeg_fail(bits->context, KOSDEC_SFD_MPEG_TRUNCATED);
        if(word == 2049)
            break;
        if(word == 2048) {
            run = sfd_bits_take(bits, 6);
            unsigned value = sfd_bits_take(bits, 12);
            if(!value || value == 2048)
                media_mpeg_fail(bits->context, KOSDEC_SFD_MPEG_INVALID);
            level = (int)value - (value >= 2048 ? 4096 : 0);
        }
        else {
            run = (unsigned)word >> 6;
            level = word & 63;
            if(sfd_bits_take(bits, 1))
                level = -level;
        }
store:
        if(next + run >= 64)
            media_mpeg_fail(bits->context, KOSDEC_SFD_MPEG_INVALID);
        unsigned index = slice->scan[next + run];
        int magnitude = level < 0 ? -level : level;
        int value = ((2 * magnitude + !intra) * (int)slice->scale * weights[index]) >> 4;
        if(level < 0)
            value = -value;
        value = value < -2048 ? -2048 : value > 2047 ? 2047 : value;
        coef[index] = (float)value;
        parity ^= value;
        next += run + 1;
    }
    /* Eight-bit intra DC is a multiple of eight. The mismatch term
       adds less than 0.25 to an integral pixel and cannot affect rounding.
       Keep the actual coefficients when a block observer is installed. */
    if(intra && next == 1 && !bits->context->block)
        return next;
    if(!(parity & 1)) {
        coef[63] = (float)((int)coef[63] ^ 1);
        next = 64;
    }
    return next;
}
#endif
