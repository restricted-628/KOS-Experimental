#ifndef SFD_TEST_GENWAIT_H
#define SFD_TEST_GENWAIT_H
int genwait_wait(void *object, const char *message, unsigned timeout);
int genwait_wake_cnt(const void *object, int count, int error);
#endif
