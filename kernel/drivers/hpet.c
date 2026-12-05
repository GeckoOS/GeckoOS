#include <drivers/hpet.h>
#include <terminal/printf.h>
#include <mem/paging.h>
#include <mem/mmu.h>

#define FSEC_PER_SEC  1000000000000000LL

#define CAPABILITIES  0x000
#define CONFIGURATION 0x010
#define INTERRUPT     0x020
#define MAIN_COUNTER  0x0F0
// And then the timers

// CFG Bits
#define HPET_CFG_ENABLE 0x001
#define HPET_CFG_LEGACY 0x002

// Timers Bits
#define Tn_INT_ROUTE_CNF 0x3E00
#define Tn_32MODE_CNF    0x0100
#define Tn_SIZE_CAP      0x0020

// Getting the timers registers
#define HPET_Tn_CFG(n)		(0x100 + 0x20 * n)
#define HPET_Tn_CMP(n)		(0x108 + 0x20 * n)
#define HPET_Tn_ROUTE(n)	(0x110 + 0x20 * n)


struct hpet_base {
    u64 cfg_boot;

    struct hpet_timer* timers;
    u32 timers_count;
};

struct hpet_timer {
    u64 cfg_reg;
    u64 comparator_reg;
    u64 int_reg;

    u64 cfg_boot;
    u32 index;
    u32 irq;

    u32 bits32 : 1; // Is it 32 Bits?
    u32 force_bits32 : 1; // Is it forced to be in 32 Bits?
};

static volatile u64* hpet_base_address;

static u64 hpet_readq(u64 reg)
    { return hpet_base_address[reg / 8]; }
static void hpet_writeq(u64 reg, u64 data)
    { hpet_base_address[reg / 8] = data; }

#ifdef DEBUG
    static void hpet_print_id() {
        u32 id = hpet_readq(CAPABILITIES);

        dprintf("vendor_id: 0x%x\n", (id & 0xFFFF0000) >> 16);
        dprintf("legacy_replacement_capability: %s\n", (id & (1 << 15)) ? "capable" : "not capable");
        dprintf("64bits: %s\n", (id & (1 << 13)) ? "capable" : "not capable");
        dprintf("timers: %d\n", ((id & 0x00001F00) >> 8));
        dprintf("revision: 0x%x\n", (id & 0xFF));
    }

    static void hpet_print_timer(struct hpet_timer* timer) {
        dprintf("timer index: %d\n", timer->index);
        dprintf("timer irq: 0x%x\n", timer->irq);
        dprintf("timer is 32 bits: %s\n", timer->bits32 ? "yes" : "no");
        dprintf("timer is forced to 32 bits: %s\n", timer->force_bits32 ? "yes" : "no");
    }
#endif

void hpet_init(struct hpet* hpet) {
    struct hpet_base* base = kmalloc(sizeof(struct hpet_base));
    u64 hpet_freq;
    u64 cfg;
    u32 period;
    u32 channels;
    u32 id;

    vmm_map(vmm_get_pml4(), hpet->address.address, hpet->address.address, PTE_PRESENT | PTE_CACHE_DISABLE);
    hpet_base_address = (volatile u64*)hpet->address.address;

    hpet_freq = FSEC_PER_SEC;
    period = hpet_readq(CAPABILITIES) >> 32; // Read PERIOD
    hpet_freq /= period;

    #ifdef DEBUG
        hpet_print_id();
    #endif

    id = hpet_readq(CAPABILITIES); // Store the timers amount
    channels = ((id & 0x00001F00) >> 8) + 1;

    // Alloc the mem for the timers array
    base->timers_count = channels;
    base->timers = kmalloc(sizeof(struct hpet_timer) * base->timers_count);

    // Sanitize global configuration
    cfg = hpet_readq(CONFIGURATION);
    cfg &= ~(HPET_CFG_ENABLE | HPET_CFG_LEGACY);
    base->cfg_boot = cfg;
    hpet_writeq(CONFIGURATION, cfg);

    struct hpet_timer* timer = base->timers;
    for (int i = 0; i < channels; i++) {
        timer->cfg_reg = HPET_Tn_CFG(i);
        timer->comparator_reg = HPET_Tn_CMP(i);
        timer->int_reg = HPET_Tn_ROUTE(i);
        timer->index = i;

        timer->cfg_boot = cfg = hpet_readq(timer->cfg_reg);
        timer->irq = (cfg & Tn_INT_ROUTE_CNF) >> 9;
        timer->force_bits32 = cfg & Tn_32MODE_CNF;
        timer->bits32 = !(cfg & Tn_SIZE_CAP);

        #ifdef DEBUG
            hpet_print_timer(timer);
        #endif

        timer++;
    }

    hpet_writeq(CONFIGURATION, base->cfg_boot | HPET_CFG_ENABLE); // Enable HPET
}
