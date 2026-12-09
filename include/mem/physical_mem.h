#pragma once
#include <boot/multiboot2.h>
#include <sys/types.h>

#define AP_TRAMPOLINE_ADDR 0x8000
#define AP_TRAMPOLINE_SIZE 0x1000

// Frees memory blocks
void free_blocks(const void *address, u32 num_blocks);

// Marks the memory block at the given bit as occupied
void set_block(u32 bit);

// Allocates blocks of memory for future use
void *allocate_blocks(u32 num_blocks);

// Reserves the memory region starting at base_address so it is never handed out
void deinitialize_memory_region(u64 base_address, u64 size);
u64 pmm_reserved_end(void); // First address after the kernel image and the PMM bitmap

// Initializes the PMM using the memory map from the multiboot info
void initialize_memory_manager_from_mbi(u64 mbi_addr);

// Finds the first run of free blocks for allocation
i32 find_first_free_blocks(u32 num_blocks);
