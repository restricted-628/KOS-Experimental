/* KallistiOS ##version## */
#include <dc/sound/mixer.h>
#include <errno.h>

static unsigned limit(int x, int max) {
    return x < 0 ? 0 : x > max ? (unsigned)max : (unsigned)x;
}

int snd_engine_eval(const snd_control_point_t *table, size_t count, uint32_t rpm,
                    const snd_engine_bias_t *bias, snd_control_point_t *out) {
    snd_control_point_t point;
    if(!out || !bias || bias->semitones < -48 || bias->semitones > 48 ||
       bias->cents < -100 || bias->cents > 100) {
        errno = EINVAL;
        return -1;
    }
    if(snd_control_eval(table, count, rpm, &point)) return -1;
    /* Q24 powers of two for 1, 2, 4, ... 4096 cents. */
    static const uint32_t ratio[] = {
        16786910, 16796609, 16816024, 16854923, 16932989, 17090209, 17409040, 18064659, 19450897, 22550665, 30310900, 54761805, 178745705
    };
    int cents = bias->semitones * 100 + bias->cents;
    unsigned magnitude = cents < 0 ? -cents : cents;
    uint64_t scale = 1u << 24;
    for(unsigned bit = 0; magnitude; ++bit, magnitude >>= 1)
        if(magnitude & 1)
            scale = (scale * ratio[bit] + (1u << 23)) >> 24;
    uint64_t hz = cents < 0 ? (((uint64_t)point.hz << 24) + scale / 2) / scale :
                              ((uint64_t)point.hz * scale + (1u << 23)) >> 24;
    point.hz = hz > 192000 ? 192000 : hz ? (uint32_t)hz : 1;
    point.pan = limit(point.pan + bias->pan, 255);
    point.send = limit(point.send + bias->send, 15);
    point.cutoff = limit(point.cutoff + bias->cutoff, 8191);
    *out = point;
    return 0;
}
