/* Private process loader boundary. */
#ifndef KOS_VM_IMAGE_H
#define KOS_VM_IMAGE_H
#include <kos/vm_process.h>
#include <kos/fs.h>

struct process;
int vm_process_claim(struct process **out);
int vm_process_complete(struct process *p, int rc, vm_process_result_t *result);

/* For ELF, fd is positioned at initialized data. The pager takes ownership
   of this same open description for text. Flat images pass NULL. */
int vm_process_launch(struct process *p, const vm_process_image_t *image,
                      const vm_process_shared_t *view, file_t *fd);
#endif
