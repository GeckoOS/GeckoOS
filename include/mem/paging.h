#pragma once
// VMM - Virtual memory manager
#include <arch/x86_64/isr.h>
#include <sys/types.h>
#include <stdbool.h>

#define PAGE_SIZE        4096ULL
#define PT_ENTRIES       512

#define VIRT 0xFFFFFFFF80100000ULL

#define PML4_INDEX(a)  (((u64)(a) >> 39) & 0x1FF)
#define PDPT_INDEX(a)  (((u64)(a) >> 30) & 0x1FF)
#define PD_INDEX(a)    (((u64)(a) >> 21) & 0x1FF)
#define PT_INDEX(a)    (((u64)(a) >> 12) & 0x1FF)

typedef enum {
    PTE_PRESENT        = (1ULL << 0),
    PTE_WRITABLE       = (1ULL << 1),
    PTE_USER           = (1ULL << 2),
    PTE_WRITE_THROUGH  = (1ULL << 3),
    PTE_CACHE_DISABLE  = (1ULL << 4),
    PTE_ACCESSED       = (1ULL << 5),
    PTE_DIRTY          = (1ULL << 6),
    PTE_HUGE           = (1ULL << 7),
    PTE_GLOBAL         = (1ULL << 8),
    PTE_NX             = (1ULL << 63),
    PTE_ADDR_MASK      = 0x000FFFFFFFFFF000ULL
} pte_flags_t;

typedef u64 pte_t;

typedef struct {
    pte_t entries[PT_ENTRIES];
} __attribute__((aligned(4096))) page_table_t;

static inline u64 pte_get_phys(pte_t e)   { return e & PTE_ADDR_MASK; }
static inline bool     pte_is_present(pte_t e) { return (e & PTE_PRESENT) != 0; }

// Initializing the memory
bool          vmm_init(void);
// Maps an address from its physical position to a virtual one in the page table
bool          vmm_map(page_table_t *pml4, u64 phys, u64 virt, u64 flags);
// Unmaps a virtual address from the given page table
void          vmm_unmap(page_table_t *pml4, u64 virt);
// Gets the real address from a virtual one in a page table
u64      vmm_get_phys(page_table_t *pml4, u64 virt);
// Gets the current page table
page_table_t *vmm_get_pml4(void);
// Sets the current page table
bool          vmm_set_pml4(page_table_t *pml4);

// Maps a memory region of the given address and size into the current page table
u64      mmio_map(u64 phys, u64 size);
// Unmaps a region from the current page table
int mmio_unmap(u64 virt, u64 size);
// Page fault handler called by the ISR
void page_fault(registers_t* regs);
// Allocates a page table
page_table_t *alloc_table(void);

#define DO_PAGE_FAULT() (*((u8*)0xA00000000) = 0)