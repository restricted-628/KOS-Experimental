/* Small demonstration of using the CD file system; note that this
   applies pretty equally to all the other file systems. */

#include <kos.h>
#include <dc/fs_iso9660.h>
#include <stdalign.h>


static alignas(32) char buffer[2048];
void cdfs_test(void) {
    file_t fd;
    file_t d;
    const dirent_t *de;
    ssize_t amt;

    printf("/cd uses %s commands\n",
           fs_iso9660_get_backend() == FS_ISO9660_BACKEND_DIRECT ? "direct SPI" : "BIOS");

    printf("Reading directory from CD-Rom:\r\n");

    /* Read and print the root directory */
    d = fs_open("/cd", O_RDONLY | O_DIR);

    if(d == FILEHND_INVALID) {
        printf("Can't open root!\r\n");
        return;
    }

    while((de = fs_readdir(d))) {
        printf("%s  /  ", de->name);

        if(de->size >= 0) {
            printf("%d\r\n", de->size);
        }
        else {
            printf("DIR\r\n");
        }
    }

    fs_close(d);

    /* Read and print a file called README.TXT (if any) */
    fd = fs_open("/cd/readme.txt", O_RDONLY);

    if(fd == FILEHND_INVALID) {
        printf("Can't open file README.TXT for reading.\r\n");
        return;
    }

    while((amt = fs_read(fd, buffer, sizeof(buffer))) > 0) {
        if(fwrite(buffer, 1, amt, stdout) != (size_t)amt)
            break;
    }
    if(amt < 0)
        perror("read /cd/readme.txt");

    fs_close(fd);
}

int main(int argc, char **argv) {
    cdfs_test();
    return 0;
}
