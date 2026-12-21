#ifndef TEST_PLAYER_THREAD_H
#define TEST_PLAYER_THREAD_H
#define THD_SERVICE_EXECUTOR 0x20
typedef struct kthread { unsigned flags; } kthread_t;
extern _Thread_local kthread_t *thd_current;
void mock_pause(void);
static inline void thd_sleep(unsigned ms) {
    while(ms--) mock_pause();
}
#endif
