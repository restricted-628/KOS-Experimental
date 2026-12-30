/* Pack two menu strings on the host, then read them by ID from resident RAM. */
#include <kos.h>
#include <kosdec/afs.h>
#include <string.h>

KOS_INIT_FLAGS(INIT_DEFAULT);

extern const unsigned char messages_data[];
extern const int messages_size;

static ptrdiff_t read_at(void *context, uint64_t offset, void *dst, size_t bytes) {
    (void)context;
    if(offset >= (size_t)messages_size)
        return 0;
    size_t left = (size_t)messages_size - (size_t)offset;
    size_t count = bytes < left ? bytes : left;
    memcpy(dst, messages_data + offset, count);
    return (ptrdiff_t)count;
}

int main(void) {
    struct kosdec_afs archive;
    if(kosdec_afs_open(&archive, read_at, NULL, messages_size) != KOSDEC_AFS_OK)
        return 1;
    for(unsigned id = 0; id < 2; ++id) {
        struct kosdec_afs_member member;
        char text[128];
        size_t used;
        if(kosdec_afs_get(&archive, id, &member) != KOSDEC_AFS_OK ||
           member.bytes > sizeof(text) ||
           kosdec_afs_read(&member, 0, text, sizeof(text), &used) != KOSDEC_AFS_OK ||
           used != member.bytes)
            return 1;
        printf("%.*s", (int)used, text);
    }
    return 0;
}
