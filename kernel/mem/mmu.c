#include <sys/types.h>
#include <mem/mmu.h>
#include <boot/multiboot2.h>
#include <terminal/printf.h>

static void *heap_ptr;
static void *heap_end;

static header_t* head;

void kalloc_init(u64 start, u64 size) {
    heap_ptr = (void*)start;
    heap_end = heap_ptr + size;

    head = (header_t*)heap_ptr;
    head->size = size - sizeof(header_t); // The header itself lives in the region
    head->free = 1;
    head->next = NULL;

    #ifdef DEBUG
        dprintf("kalloc initialized with; {address: %p, size: %llub}\n", head, head->size);
    #endif
}

static header_t* get_free_block(u64 size) {
    for (header_t* cur = head; cur; cur = cur->next) {
        if (cur->free && cur->size >= size)
            return cur;
    }
    return NULL;
}
 
static void split_block(header_t* block, u64 size) {
    u64 spare = block->size - size;
    if (spare < sizeof(header_t) + HEAP_ALIGN)
        return;
 
    header_t* rest = (header_t*)((char*)(block + 1) + size);
    rest->size = spare - sizeof(header_t);
    rest->free = 1;
    rest->next = block->next;
    block->next = rest;
    block->size = size;
}
 
void* kmalloc(u64 size) {
    if (!size) return NULL;
    if (size > (u64)-1 - (HEAP_ALIGN - 1)) return NULL;
    size = ALIGN(size, HEAP_ALIGN);
 
    header_t* block = get_free_block(size);
    if (!block) {
#ifdef DEBUG
        dprintf("there is no available header\n");
#endif
        return NULL;
    }
 
    split_block(block, size);
    block->free = 0;
 
    return block + 1;
}

void kfree(void *p) {
    if (!p) return;

    header_t* header = p - sizeof(header_t);
    header->free = 1;

    // Merge adjacent free blocks so the heap doesn't fragment forever
    for (header_t* cur = head; cur; cur = cur->next) {
        while (cur->free && cur->next && cur->next->free &&
               (char*)(cur + 1) + cur->size == (char*)cur->next) {
            cur->size += sizeof(header_t) + cur->next->size;
            cur->next  = cur->next->next;
        }
    }
}

void* get_kalloc_end()
    { return heap_end; }

#ifdef DEBUG
    void dump_heap() {
        debug_printf(NULL, "\n-- Heap dump --\n\n\r");

        header_t* curl = head;

        while (curl) {
            debug_printf(NULL, "block; {address: %p, size: %llu, free: %d}\n\r", curl, curl->size, curl->free);

            curl = curl->next;
        }

        debug_printf(NULL, "\n-- Heap dump end --\n\r");
    }
#endif

extern struct multiboot2_mmap_entry heap;
void* get_heap_addr()
    { return (void*)heap.base_addr; }
u64 get_heap_length()
    { return heap.length; }