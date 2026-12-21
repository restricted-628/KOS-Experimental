#ifndef TEST_SEEK_FS_H
#define TEST_SEEK_FS_H
#include <sys/types.h>
typedef int file_t;
off_t fs_seek(file_t, off_t, int);
ssize_t fs_read(file_t, void *, size_t);
ssize_t fs_total(file_t);
#endif
