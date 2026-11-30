#include <scheduler/process.h>
#include <fs/fs.h>
#include <mem/mmu.h>
#include <sys/std.h>
#include <mem/physical_mem.h>
#include <mem/paging.h>
#include <gk/io.h>
#include "drivers/apic/lapic.h"
#include "sys/types.h"
#include <arch/x86_64/isr.h>
#include <drivers/vga.h>
#include <terminal/printf.h>
#include <drivers/framebuffer.h>

#define MAX_PROCESSES 16

static u32 current_index = 0;
u32        nr_processes  = 0;
u32        nextid        = 0;

typedef struct {
    Process     *data[MAX_PROCESSES];
    unsigned int head;
    unsigned int tail;
} Queue;
Queue *process_queue = NULL;

int enqueue(Queue **q, Process *v)
{
    sti();
    if (*q == NULL) {
        *q = kmalloc(sizeof(Queue));
        if (*q == NULL) { sti(); return -1; }
        (*q)->head = 0;
        (*q)->tail = 0;
    }
    sti();

    unsigned int next = ((*q)->tail + 1) & (MAX_PROCESSES - 1);
    if (next == (*q)->head) return -1;

    (*q)->data[(*q)->tail] = v;
    (*q)->tail             = next;
    return 0;
}

Process *dequeue(Queue *q)
{
    if (q->head == q->tail) return NULL;
    Process *p = q->data[q->head];
    q->head = (q->head + 1) & (MAX_PROCESSES - 1);
    return p;
}

static page_table_t *new_address_space(void)
{
    page_table_t *pml4 = (page_table_t *)allocate_blocks(1);
    if (!pml4) return NULL;
    memset(pml4, 0, sizeof(page_table_t));
    return pml4;
}

extern struct multiboot2_mmap_entry max_mem_used;
u32 create_process(void *entry_point, u64 entry_to, void *data_point, u64 data_to)
{
    page_table_t *pml4 = new_address_space();

    // Map the memory
    for (u64 phys = 0; phys < 0x1000000; phys += PAGE_SIZE) {
        if (!vmm_map(pml4, phys, phys, PTE_PRESENT | PTE_WRITABLE))
            return false;
    }
    for (u64 phys = max_mem_used.base_addr; phys < max_mem_used.length; phys += PAGE_SIZE) {
        if (!vmm_map(pml4, phys, phys, PTE_PRESENT | PTE_WRITABLE))
            return false;
    }

    if (g_fb_addr) {
        u64 fb_phys_start = g_fb_addr & ~((u64)PAGE_SIZE - 1);
        u64 fb_size       = (u64)g_fb_height * g_fb_pitch;
        u64 fb_pages      = (fb_size + PAGE_SIZE - 1) / PAGE_SIZE + 1;
        for (u64 i = 0; i < fb_pages; i++) {
            u64 p = fb_phys_start + i * PAGE_SIZE;
            if (!vmm_map(pml4, p, p,
                         PTE_PRESENT | PTE_WRITABLE | PTE_CACHE_DISABLE))
                return false;
        }
    }

    // LAPIC
    u64 lapic = (u64)get_lapic_base();
    vmm_map(pml4, lapic, lapic, PTE_WRITABLE | PTE_CACHE_DISABLE);

    // The process
    for (u64 phys = 0; phys < 0x1000; phys += PAGE_SIZE) {
        if (!vmm_map(pml4, (u64)entry_point + phys, entry_to + phys, PTE_PRESENT | PTE_WRITABLE))
            return false;
    }
    /* for (u64 phys = 0; phys < 0x1000; phys += PAGE_SIZE) {
        if (!vmm_map(pml4, (u64)data_point + phys, data_to + phys, PTE_PRESENT | PTE_WRITABLE))
            return false;
    } */

    Process *proc      = kmalloc(sizeof(Process));
    proc->id           = ++nextid;
    proc->pml4         = pml4;
    proc->priority     = 1;
    proc->state        = ACTIVE;
    proc->thread_count = 1;

    Thread *main_thread       = &proc->threads[0];
    main_thread->kernel_stack = NULL;
    main_thread->parent       = proc;
    main_thread->priority     = 1;
    main_thread->state        = ACTIVE;
    main_thread->stack        = NULL;
    main_thread->stack_limit  = (void *)((u64)main_thread->stack + PAGE_SIZE);
    main_thread->pgm_buf      = 0;
    main_thread->pgm_size     = 0;

    memset(&main_thread->regs, 0, sizeof(main_thread->regs));
    main_thread->regs.rip    = (u64)entry_point;
    main_thread->regs.rflags = 0x200;

    /* Map a 4 KB user stack above the program buffer */
    u64 stack_virt = main_thread->pgm_buf + main_thread->pgm_size + PAGE_SIZE;
    void *phys = allocate_blocks(1);
    vmm_map(pml4, (u64)phys, stack_virt, PTE_PRESENT | PTE_WRITABLE);

    main_thread->regs.rsp = stack_virt;

    nr_processes++;
    enqueue(&process_queue, proc);
    switch_task();
    return proc->id;
}

void execute_process(Process *proc)
{
    if (!proc->id || !proc->pml4) return;

    u64 entry_point = proc->threads[0].regs.rip;
    u64 proc_stack  = proc->threads[0].regs.rsp;
    vmm_set_pml4(proc->pml4);
    
    __asm__ __volatile__(
        "cli\n"
        "pushq $0x10\n"         /* SS */
        "pushq %[rsp]\n"        /* RSP */
        "pushq $0x200\n"        /* RFLAGS: IF=1 */
        "pushq $0x08\n"         /* CS  */
        "pushq %[rip]\n"        /* RIP  hehe*/
        "iretq\n"
        :
        : [rip] "r"(entry_point), [rsp] "r"(proc_stack)
        : "memory"
    );
}

void switch_task(void)
{
    Process *v = dequeue(process_queue);
    if (v) execute_process(v);
}