/* KOS data sender. Adapted from NetBSD 11 tcp_congctl.c (Reno) and
   tcp_input.c (tcp_xmit_timer). See NETBSD-LICENSES for notices. */
#ifndef KOS_NET_TCP_FLOW_H
#define KOS_NET_TCP_FLOW_H

#include <stdint.h>
#include <stdbool.h>

struct tcp_flow {
    uint32_t window, threshold, credit;
    uint32_t srtt8, deviation4, timeout;
    uint32_t sample_end;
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
                             uint32_t flight, bool timeout) {
    uint32_t segments = flight / (2 * mss);
    f->threshold = (segments < 2 ? 2 : segments) * mss;
    f->credit = 0;
    f->sampling = false; /* ACKs after retransmission have ambiguous RTT. */
    f->window = timeout ? mss : f->threshold + 3 * mss;
    if(timeout) {
        f->duplicates = 0;
        f->timeout = f->timeout < 30000 ? 2 * f->timeout : 60000;
    }
}

static inline void flow_ack(struct tcp_flow *f, uint32_t mss, uint32_t bytes,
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
    if(f->duplicates >= 3)
        f->window = f->threshold;
    else if(f->window < f->threshold)
        f->window += bytes < mss ? bytes : mss;
    else if((f->credit += bytes) >= f->window) {
        f->credit -= f->window;
        f->window += mss;
    }
    if(f->window > UINT16_MAX)
        f->window = UINT16_MAX;
    f->duplicates = 0;
}
#endif
