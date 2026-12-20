#ifndef ADX_NAMED_TEST_THREAD_H
#define ADX_NAMED_TEST_THREAD_H
#include "../../player_include/kos/thread.h"
typedef struct kthread { int id; } kthread_t;
kthread_t *thd_get_current(void);
#endif
