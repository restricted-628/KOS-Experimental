/* Internal interface between the MMU and the file pager. */
#ifndef KOS_VM_DEMAND_PRIVATE_H
#define KOS_VM_DEMAND_PRIVATE_H
#include <kos/vm.h>
#include <kos/irq.h>
#include <kos/thread.h>
#include <kos/genwait.h>
#ifndef KOS_VM_DP1_HOST_TEST
_Static_assert(sizeof(irq_context_t) == 256, "private return bridge copies 64 words");
#endif
#define VM_DP1_USERS 8u
typedef struct vm_demand vm_demand_t;
typedef enum { VM_DP1_IDLE, VM_DP1_SAVED, VM_DP1_WAITING,
               VM_DP1_LOADING, VM_DP1_RETRY, VM_DP1_FAILED } vm_demand_state_t;
/* Only after normal refill and prepared faults decline the miss. */
bool vm_demand_defer(mmucontext_t *, irq_t, irq_context_t *, uint32_t,
                     uint32_t, uint32_t);
int vm_demand_prepare(vm_demand_t *);
int vm_demand_user_page(vm_demand_t *, size_t page, irq_t event);
/* Caller excludes IRQs and immediately uses the private return bridge on true.
   On false it must allow scheduling and prepare again before terminal entry. */
bool vm_demand_retry_locked(vm_demand_t *, irq_context_t **, irq_context_t **);
bool vm_demand_terminal_locked(vm_demand_t *);
void vm_demand_recover(vm_demand_t *) __attribute__((noreturn));
void vm_demand_return(irq_context_t *, irq_context_t *) __attribute__((noreturn));
void vm_demand_stop(void) __attribute__((noreturn));
#endif
