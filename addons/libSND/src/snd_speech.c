/* KallistiOS ##version## */
#include <dc/sound/record.h>
#include <errno.h>
#include <limits.h>
#include <stdlib.h>

static int fail(int error) {
    errno = error;
    return -1;
}

static bool active(const int16_t *p, unsigned n, unsigned gate) {
    int low = p[0], high = p[0];
    for(unsigned i = 1; i < n; ++i) {
        if(p[i] > high) high = p[i];
        if(p[i] < low) low = p[i];
    }
    return (unsigned)(high - low) > gate;
}

/* Normalize lagged absolute differences to remove sensitivity to overall
   level and DC offset. The largest sum is under 256 * 65535. */
static void shape(uint8_t *features, const int16_t *p, unsigned n) {
    static const unsigned lag[] = {1, 2, 3, 5, 8, 13, 21, 34};
    unsigned sums[8], peak = 1;
    for(unsigned k = 0; k < 8; ++k) {
        unsigned sum = 0;
        for(unsigned i = 34; i < n; ++i)
            sum += abs((int)p[i] - p[i - lag[k]]);
        sums[k] = sum;
        if(sum > peak) peak = sum;
    }
    for(unsigned k = 0; k < 8; ++k)
        features[k] = sums[k] * 255u / peak;
}

int snd_speech_analyze(snd_speech_template_t *out, uint32_t id,
                       const int16_t *pcm, size_t samples, uint32_t rate,
                       unsigned gate) {
    if(!out || !pcm || gate > 65535 || (rate != 8000 && rate != 11025 && rate != 16000))
        return fail(EINVAL);
    unsigned n = (rate * 16 + 500) / 1000;
    size_t first = 0, end = samples / n;
    while(first < end && !active(pcm + first * n, n, gate)) ++first;
    while(first < end && !active(pcm + (end - 1) * n, n, gate)) --end;
    if(end - first < 2) return fail(ENODATA);
    if(end - first > SND_SPEECH_WINDOWS) return fail(E2BIG);
    *out = (snd_speech_template_t){.rate=rate, .id=id, .count=end - first};
    for(unsigned i = 0; i < out->count; ++i) {
        const int16_t *p = pcm + (first + i) * n;
        if(active(p, n, gate)) shape(out->shape[i], p, n);
    }
    return 0;
}

/* Dynamic time warping with two rows. Cost is normalized by the longer
   recording, so repeating a similar sound does not require exact timing. */
static unsigned distance(const snd_speech_template_t *a, const snd_speech_template_t *b) {
    unsigned rows[2][SND_SPEECH_WINDOWS + 1];
    rows[0][0] = 0;
    for(unsigned j = 1; j <= b->count; ++j) rows[0][j] = UINT_MAX;
    for(unsigned i = 1; i <= a->count; ++i) {
        unsigned *current = rows[i & 1], *prev = rows[(i - 1) & 1];
        current[0] = UINT_MAX;
        for(unsigned j = 1; j <= b->count; ++j) {
            unsigned best = prev[j - 1];
            if(prev[j] < best) best = prev[j];
            if(current[j - 1] < best) best = current[j - 1];
            for(unsigned k = 0; k < 8; ++k)
                best += abs(a->shape[i - 1][k] - b->shape[j - 1][k]);
            current[j] = best;
        }
    }
    unsigned longest = a->count > b->count ? a->count : b->count;
    return rows[a->count & 1][b->count] / longest;
}

int snd_speech_match(const snd_speech_template_t *query,
                     const snd_speech_template_t *dictionary, size_t count,
                     unsigned max_cost, uint32_t *id, unsigned *cost) {
    if(!query || !dictionary || !count || !id || !cost ||
       query->count < 2 || query->count > SND_SPEECH_WINDOWS)
        return fail(EINVAL);
    unsigned best = UINT_MAX;
    uint32_t winner = 0;
    bool tied = false;
    for(size_t i = 0; i < count; ++i) {
        const snd_speech_template_t *item = dictionary + i;
        if(item->rate != query->rate || item->count < 2 || item->count > SND_SPEECH_WINDOWS)
            return fail(EINVAL);
        unsigned score = distance(query, item);
        if(score < best) {
            best = score;
            winner = item->id;
            tied = false;
        }
        else if(score == best && item->id != winner) tied = true;
    }
    *cost = best;
    if(tied || best > max_cost) return 0;
    *id = winner;
    return 1;
}
