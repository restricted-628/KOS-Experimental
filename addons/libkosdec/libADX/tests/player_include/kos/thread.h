#ifndef TEST_PLAYER_THREAD_H
#define TEST_PLAYER_THREAD_H
void mock_pause(void);
static inline void thd_sleep(unsigned ms) {
    while(ms--) mock_pause();
}
#endif
