#ifndef _MEM_H
#define _MEM_H

#include <sys/types.h>

#define ALIGN(x, y) (((x) + (y-1)) & ~(y-1))

#define KERNEL_VIRT_BASE 0xFFFFFFFF80000000

#define HEAP_ALIGN 16
#define KERNEL_HEAP_MAX (32ULL * 1024 * 1024) // Must stay identity mapped by vmm_init()
typedef struct header {
    u64 size;
    unsigned int free : 1;
    struct header* next;
} __attribute__((aligned(HEAP_ALIGN))) header_t;


void  kalloc_init(u64 start, u64 size);

void* kmalloc(u64 size);
void kfree(void* p);

#ifdef DEBUG
    void dump_heap();
#endif

void* get_heap_addr();
void* get_kalloc_end(); // End of the kernel heap (exclusive)
u64 get_heap_length();

#endif
