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
       p[8] != 0x80)
        media_mpeg_fail(header->context, KOSDEC_SFD_MPEG_INVALID);
    /* P has a forward pair. B adds an independent backward pair.
       The base header must carry half-pel mode and the f_code escape. */
    for(unsigned dir = 0; dir < type - 1; ++dir) {
        unsigned horizontal = p[4 + dir] & 15, vertical = p[5 + dir] >> 4;
        if(!horizontal || horizontal > 7 || !vertical || vertical > 7 ||
           config[dir].full_pixel || config[dir].residual_bits != 6)
            media_mpeg_fail(header->context, KOSDEC_SFD_MPEG_INVALID);
        config[dir].residual_bits = horizontal - 1;
        config[dir].vertical_bits = vertical - 1;
    }
}

/* The linear quantizer is twice the slice code. Truncate magnitudes
   toward zero, saturate, then enforce odd parity on the complete block.
   Keep the MPEG-1 oddification tables out of this path. */
static inline int sfd_mpeg2_value(int level, unsigned scale, unsigned weight, bool intra) {
    unsigned magnitude = level < 0 ? -level : level;
    int value = ((2 * magnitude + !intra) * scale * weight) >> 4;
    if(level < 0)
        value = -value;
    return value < -2048 ? -2048 : value > 2047 ? 2047 : value;
}

static __attribute__((noinline)) unsigned sfd_mpeg2_coefficients(
    struct sfd_slice *slice, float *coef, unsigned next, bool intra) {
    struct sfd_bits *bits = &slice->bits;
    const uint8_t *weights = intra ? slice->intra_weights : slice->inter_weights;
    int parity = (int)coef[0];
    /* Reserve the worst case once per block. The last symbol is EOB
       or a run past coefficient 63. Keep the scalar tail for short
       reads and callers with a tight work limit. */
    if(bits->context->work_limit - bits->context->stats.work >= 65 * 3) {
        size_t pos = bits->position;
        unsigned cost = 0;
        unsigned scale = slice->scale;
        bool flat_inter = !intra && slice->default_inter;
        if(!next && bits->end - pos >= 9) {
            const uint8_t *p = bits->bytes + (pos >> 3);
            unsigned pair = ((unsigned)p[0] << 8) | p[1];
            unsigned code = (pair >> (14 - (pos & 7))) & 3;
            if(code >= 2) {
                int value = (int)(3 * scale * weights[0] >> 4);
                parity = code == 2 ? value : -value;
                coef[0] = (float)parity;
                pos += 2;
                cost += 2;
                next = 1;
            }
        }
        while(bits->end - pos >= 25) {
            const uint8_t *p = bits->bytes + (pos >> 3);
            unsigned pair = ((unsigned)p[0] << 8) | p[1];
            unsigned prefix = (pair >> (7 - (pos & 7))) & 511;
            unsigned run;
            int level;
            if(prefix >= 16) {
                unsigned field = slice->signed_coeff[prefix];
                if(!field) {
                    bits->position = pos + 2;
                    bits->context->stats.work += cost + 1;
                    goto complete;
                }
                level = (int8_t)field;
                run = (field >> 8) & 15;
                pos += field >> 12;
            } else {
                unsigned window = ((pair << 16) | ((unsigned)p[2] << 8) | p[3]) << (pos & 7);
                if(prefix >= 8) {
                    unsigned escape = (window >> 8) & 4095;
                    if(!(escape & 2047))
                        break;
                    run = (window >> 20) & 63;
                    level = (int)escape - (escape >= 2048 ? 4096 : 0);
                    pos += 24;
                    ++cost;
                } else {
                    unsigned word = window >> 16;
                    if(word < 16)
                        break;
                    unsigned field = sfd_coeff_codes[sfd_long_coeff(word)].field;
                    unsigned len = (field >> 12) + 2;
                    run = (field >> 6) & 63;
                    level = field & 63;
                    if((window >> (32 - len)) & 1)
                        level = -level;
                    pos += len;
                }
            }
            cost += 2;
            next += run;
            if(next >= 64) {
                bits->context->stats.work += cost;
                media_mpeg_fail(bits->context, KOSDEC_SFD_MPEG_INVALID);
            }
            unsigned index = slice->scan[next++];
            /* Unit inter matrix (16) cancels the divisor. The largest
               magnitude in this range gives 65 * 31, below saturation. */
            int value;
            if(flat_inter && (unsigned)(level + 32) <= 64)
                value = (2 * level + (level < 0 ? -1 : 1)) * (int)scale;
            else
                value = sfd_mpeg2_value(level, scale, weights[index], intra);
            coef[index] = (float)value;
            parity ^= value;
        }
        bits->position = pos;
        bits->context->stats.work += cost;
    }
    for(;;) {
        unsigned run;
        int level;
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
        if(next + run >= 64)
            media_mpeg_fail(bits->context, KOSDEC_SFD_MPEG_INVALID);
        unsigned index = slice->scan[next + run];
        int value = sfd_mpeg2_value(level, slice->scale, weights[index], intra);
        coef[index] = (float)value;
        parity ^= value;
        next += run + 1;
    }
complete:
    if(!(parity & 1)) {
        /* A DC-only block has an even coefficient here. Toggling the
           last AC term changes any pixel by at most cos(pi/16)^2 / 4,
           strictly below 1/4. Only a half-integral DC result can round
           differently. Observers always get the actual coefficients. */
        if(next == 1 && (parity & 7) != 4 && !bits->context->block)
            return next;
        coef[63] = (float)((int)coef[63] ^ 1);
        /* Preserve the short transform when only the mismatch bit
           occupies the high frequencies. Force a transform for DC
           halfway cases. Both the dense and observer paths see +1. */
        if(next == 1)
            next = 2;
    }
    return next;
}
#endif
