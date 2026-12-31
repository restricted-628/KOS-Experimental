/* Private interface to the SH-4 IDCT. */
#ifndef KOSDEC_SFD_PRIVATE_IDCT_H
#define KOSDEC_SFD_PRIVATE_IDCT_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* One macroblock, compacted to the 1..6 blocks with AC coefficients.
   Each target consumes 64 natural-order floats. A nonzero low_span bounds
   the occupied zigzag prefix (up to ten positions), excluding an optional
   mismatch +1 at index 63. Zero selects the general transform.
   The byte destination may be unaligned. Only intra luma can have a bias of 16. */
struct sfd_idct_target {
    uint8_t *dst;
    uint16_t stride;
    uint8_t bias;
    uint8_t low_span;
};

/* Scratch holds 64 writable floats disjoint from input and output.
   Synchronous, no callbacks or exits while XMTRX is borrowed. */
void kosdec_sfd_private_idct_render(const float *coeff,
    const struct sfd_idct_target *targets, unsigned count, bool intra,
    float *scratch);

/* Natural integral coefficients [-2048,2047], at most six 8x8 blocks.
   Disjoint element-aligned buffers. No scaling, level shift or pixel clamp.
   Normal KOS FPU profile only. Synchronous; preserves caller XMTRX. */
int kosdec_sfd_private_idct_batch(const float *coeff, int16_t *residual, size_t count);
/* Same transform/domain/state contract; both buffers need float alignment.
   Integral-valued float output, legacy binary32 signed-half bias followed by
   truncation, zero canonicalized positive. No int16 intermediate buffer. */
int kosdec_sfd_private_idct_batch_f32(const float *coeff, float *residual, size_t count);
enum kosdec_sfd_idct_class {
    KOSDEC_SFD_IDCT_ZERO, KOSDEC_SFD_IDCT_DC, KOSDEC_SFD_IDCT_DENSE
};
/* Coefficient class comes from the caller's validation pass. ZERO permits
   either sign of zero, DC requires all AC coefficients to be zero.
   The output and FPU contract is the same as batch_f32. */
int kosdec_sfd_private_idct_block_f32(const float *coeff, float *residual,
                                     enum kosdec_sfd_idct_class kind);

/* Alternate two-matrix kernel for one block in the batch_f32 domain.
   Used by fixture comparisons. Preserves caller XMTRX. */
void kosdec_sfd_private_idct_dual_f32(const float *coeff, float *residual);

#ifdef MEDIA_MPEG_IDCT_TEST
typedef void (*kosdec_sfd_private_idct_fn)(const float *, float *);
/* Test binaries alone can replace the dense transform. Zero and DC still
   use the production shortcuts. NULL selects the production default. */
void kosdec_sfd_test_idct_override(kosdec_sfd_private_idct_fn transform);
void kosdec_sfd_test_idct_normalized_f32(const float *coeff, float *residual);
#endif
#endif
