/* Private hooks. The scheduler and IRQ path work without vm-process.o. */
#ifndef KOS_VM_PROCESS_PRIVATE_H
#define KOS_VM_PROCESS_PRIVATE_H
#include <kos/thread.h>
#include <dc/mmu.h>

mmucontext_t *mmu_process_create(void);
uint32_t mmu_process_select(mmucontext_t *context, uint32_t asid);
bool mmu_process_refill(mmucontext_t *context, uint32_t address, bool write);
bool vm_process_exception(int code, irq_t event, irq_context_t *frame, unsigned trap);
bool vm_process_owns(const kthread_t *thread);
void vm_process_resume(void);
#endif
