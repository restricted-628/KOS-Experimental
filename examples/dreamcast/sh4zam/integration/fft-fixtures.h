/* KallistiOS ##version##
   Compare the phase of a shifted impulse with its analytical spectrum,
   then check inverse normalization and complex data on both backends. */
#ifndef SH4ZAM_FFT_FIXTURES_H
#define SH4ZAM_FFT_FIXTURES_H
#include <sh4zam/shz_complex.h>

static bool verify_release_fft(void) {
    static _Alignas(8) shz_complex_t samples[2048];

    for(size_t n = 1; n <= 2048; n *= 2) {
        memset(samples, 0, n * sizeof(*samples));
        samples[n > 1].real = 1.0f;
        shz_fft(samples, n);
        for(size_t k = 0; k < n; ++k) {
            float phase = -6.28318530718f * k / n;
            if(!close_enough(samples[k].real, cosf(phase)) ||
               !close_enough(samples[k].imag, sinf(phase))) {
                printf("FFT mismatch at %u/%u\n", (unsigned)k, (unsigned)n);
                return false;
            }
        }
        for(size_t k = 0; k < n; ++k) {
            samples[k].real = (int)(k % 17) / 16.0f - 0.5f;
            samples[k].imag = (int)(k % 13) / 8.0f - 0.75f;
        }
        shz_fft(samples, n);
        shz_ifft(samples, n);
        for(size_t k = 0; k < n; ++k) {
            if(!close_enough(samples[k].real, (int)(k % 17) / 16.0f - 0.5f) ||
               !close_enough(samples[k].imag, (int)(k % 13) / 8.0f - 0.75f)) {
                printf("FFT round trip mismatch at %u/%u\n", (unsigned)k, (unsigned)n);
                return false;
            }
        }
    }
    return true;
}
#endif
