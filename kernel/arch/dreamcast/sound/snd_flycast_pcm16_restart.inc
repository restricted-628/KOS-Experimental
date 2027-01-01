#include "snd_flycast_pcm16_restart.h"
#define FLYCAST_RESTART_TIMER_B UINT32_C(0xa0702894)
/* Worst RR=31 entry: 3.6 ms, rounded to 422706 Q16 units per mixer
   tick. From zero it needs 159 ticks to reach 0x3ff; allow one more. */
#define FLYCAST_RESTART_RELEASE_TICKS 160u

static int restart_wait_release(const snd_ordinary_pcm16_t *pcm,
                                const strchan_t *stream, uint64_t deadline) {
    if(restart_stopped_identity(pcm, stream, deadline, false) < 0)
        return -1;

    uint32_t count = g2_read_32(FLYCAST_RESTART_TIMER_B);
    unsigned elapsed = 0;
    while(stream_time_remaining(deadline)) {
        uint32_t next = g2_read_32(FLYCAST_RESTART_TIMER_B);
        if((count | next) & 0x700u) {
            errno = ENOTSUP;
            return -1;
        }
        /* An unobserved full traversal only drops credit. Timer B advances
           in Flycast's serialized mixer call; it is never written here. */
        elapsed += (next - count) & 0xffu;
        if(elapsed >= FLYCAST_RESTART_RELEASE_TICKS)
            return restart_stopped_identity(pcm, stream, deadline, true);
        count = next;
        thd_pass();
    }
    errno = ETIMEDOUT;
    return -1;
}
