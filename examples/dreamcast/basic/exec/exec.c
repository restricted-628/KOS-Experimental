/* KallistiOS ##version##

   exec.c
   (c)2002 Megan Potter
*/

#include <kos.h>

int main(void) {
    /* This ROM disk contains the companion program built by the Makefile.
       Only transfer control once the entire image is resident. */
    file_t f = fs_open("/rd/sub.bin", O_RDONLY);
    if(f == FILEHND_INVALID) {
        perror("open sub.bin");
        return 1;
    }

    size_t size = fs_total(f);
    if(!size || size == (size_t)-1) {
        fs_close(f);
        return 1;
    }
    uint8_t *image = malloc(size);
    if(!image) {
        fs_close(f);
        return 1;
    }

    uint64_t start = timer_us_gettime64();
    size_t loaded = 0;
    while(loaded < size) {
        ssize_t bytes = fs_read(f, image + loaded, size - loaded);
        if(bytes <= 0)
            break;
        loaded += bytes;
    }
    uint64_t elapsed = timer_us_gettime64() - start;
    fs_close(f);
    if(loaded != size) {
        printf("Incomplete sub.bin: %zu of %zu bytes\n", loaded, size);
        free(image);
        return 1;
    }

    printf("Read %zu bytes in %llu us. Replacing exec.elf with sub.bin from %p\n",
           loaded, (unsigned long long)elapsed, (void *)image);
    arch_exec(image, size);
}
