/* Copyright (C) 2026 Joseph Black */
#ifndef KOSDEC_TM2X_CLOCK_H
#define KOSDEC_TM2X_CLOCK_H

#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>

/* Track one contiguous interval of silence in the output ring. Both edges
   use the write cursor. The playback cursor reaches them later. */
typedef struct {
    uint64_t written, observed, begin, end, skipped, held_at;
    bool held;
} tm_clock_t;

static inline bool tm_hold(tm_clock_t *c, bool pause, uint64_t now) {
    if(pause == c->held)
        return true;
    if(pause) {
        if(c->end > c->observed && c->written != c->end)
            return false;
        if(c->end <= c->observed)
            c->begin = c->end = c->written;
        c->held_at = now;
    }
    else if(c->begin == c->end) {
        /* Resumed before the first silent poll. No gap to drain. */
        c->begin = c->end = 0;
    }
    c->held = pause;
    return true;
}

static inline bool tm_refill_allowed(const tm_clock_t *c, size_t queued, size_t prefill) {
    return !c->held && queued < prefill;
}

static inline void tm_supplied(tm_clock_t *c, size_t bytes) {
    c->written += bytes;
    if(c->held)
        c->end = c->written;
}

static inline bool tm_played(tm_clock_t *c, uint64_t cursor, uint64_t *played) {
    if(cursor < c->observed)
        return false;
    c->observed = cursor;
    if(cursor >= c->end && !c->held) {
        c->skipped += c->end - c->begin;
        c->begin = c->end = 0;
    }
    if(cursor > c->begin && (c->held || c->end))
        cursor = c->begin;
    *played = cursor - c->skipped;
    return true;
}

#endif
