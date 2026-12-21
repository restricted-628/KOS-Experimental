/* KOS data sender. Adapted from NetBSD 11 tcp_congctl.c (Reno) and
   tcp_input.c (tcp_xmit_timer). See NETBSD-LICENSES for notices. */
#ifndef KOS_NET_TCP_FLOW_H
#define KOS_NET_TCP_FLOW_H

#include <stdint.h>
#include <stdbool.h>

struct tcp_flow {
    uint32_t window, threshold, credit;
    uint32_t srtt8, deviation4, timeout;
    uint32_t sample_end, recover, retry;
    enum { FLOW_NORMAL, FLOW_FAST, FLOW_TIMEOUT } recovery;
    uint64_t sample_time;
    unsigned duplicates;
    bool sampling;
};

static inline void flow_init(struct tcp_flow *f, uint32_t mss) {
    *f = (struct tcp_flow) {
        .window = 10 * mss, .threshold = UINT16_MAX, .timeout = 2000,
    };
}

static inline void flow_loss(struct tcp_flow *f, uint32_t mss,
                             uint32_t una, uint32_t high, bool timeout) {
    uint32_t flight = high - una;
    uint32_t segments = flight / (2 * mss);
    f->threshold = (segments < 2 ? 2 : segments) * mss;
    f->credit = 0;
    f->recovery = timeout ? FLOW_TIMEOUT : FLOW_FAST;
    f->recover = high;
    f->retry = una;
    f->sampling = false; /* ACKs after retransmission have ambiguous RTT. */
    f->window = timeout ? mss : f->threshold + 3 * mss;
    if(timeout) {
        f->duplicates = 0;
        f->timeout = f->timeout < 30000 ? 2 * f->timeout : 60000;
    }
}

static inline void flow_sample(struct tcp_flow *f, uint32_t end, uint64_t now) {
    if(!f->sampling && f->recovery == FLOW_NORMAL) {
        f->sampling = true;
        f->sample_end = end;
        f->sample_time = now;
    }
}

/* A partial ACK in fast recovery exposes the next hole (RFC 6582). */
static inline bool flow_ack(struct tcp_flow *f, uint32_t mss, uint32_t bytes,
                            uint32_t ack, uint64_t now) {
    if(f->sampling && (int32_t)(ack - f->sample_end) >= 0) {
        uint64_t elapsed = now - f->sample_time;
        uint32_t rtt = elapsed > 60000 ? 60000 : elapsed ? elapsed : 1;
        if(!f->srtt8) {
            f->srtt8 = 8 * rtt;
            f->deviation4 = 2 * rtt;
        }
        else {
            int32_t delta = (int32_t)rtt - (int32_t)(f->srtt8 >> 3);
            f->srtt8 += delta;
            if(delta < 0)
                delta = -delta;
            f->deviation4 += (uint32_t)delta - (f->deviation4 >> 2);
        }
        uint32_t rto = (f->srtt8 >> 3) + f->deviation4;
        f->timeout = rto < 200 ? 200 : rto > 60000 ? 60000 : rto;
        f->sampling = false;
    }
    f->duplicates = 0;
    if(f->recovery == FLOW_FAST) {
        if((int32_t)(ack - f->recover) < 0) {
            f->window = f->window > bytes ? f->window - bytes : 0;
            if(bytes >= mss)
                f->window += mss;
            if(f->window < mss)
                f->window = mss;
            return true;
        }
        f->recovery = FLOW_NORMAL;
        f->window = f->threshold;
        return false;
    }
    if(f->recovery == FLOW_TIMEOUT) {
        if((int32_t)(ack - f->recover) >= 0)
            f->recovery = FLOW_NORMAL;
        else if((int32_t)(ack - f->retry) > 0)
            f->retry = ack;
    }
    if(f->window < f->threshold)
        f->window += bytes < mss ? bytes : mss;
    else if((f->credit += bytes) >= f->window) {
        f->credit -= f->window;
        f->window += mss;
    }
    if(f->window > UINT16_MAX)
        f->window = UINT16_MAX;
    return false;
}
#endif
