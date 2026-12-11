#include "drivers/drives.h"
#include "fs/fs.h"
#include <drivers/acpi/acpi-driver.h>
#include <drivers/clock/lapic.h>
#include <drivers/ps2.h>
#include <drivers/clock/pit.h>
#include <mem/mmu.h>
#include <colors.h>
#include <commands.h>
#include <drivers/apic/ioapic.h>
#include <arch/x86_64/idt.h>
#include <arch/x86_64/irq.h>
#include <mem/paging.h>
#include <mem/physical_mem.h>
#include <net/arp.h>
#include <net/net.h>
#include <terminal/terminal.h>
#include <terminal/printf.h>
#include <drivers/pci.h>
#include <fs/types/devfs.h>
#include <sys/errno.h>
#ifdef DEBUG
#   ifdef ACPI_ENABLED
#       include <drivers/acpi/acpi.h>
#   endif
    #include <drivers/serial.h>
#endif

#define GECKO_VERSION "26.03"

void process_input(unsigned char *buffer)
    { run_command(buffer, TERM_COLOR); }

void kmain();

#ifdef DEBUG
    extern struct multiboot2_tag_bootloader_name* bootloader_info;
#endif

bool has_apic;

typedef void (*driver_init)();
driver_init drivers[] = {
    terminal_init,
    enumerate_pci,
    pci_detect_controllers,
    net_init,
    arp_init,
    keyboard_install
};

extern u64 _data_start;

__attribute__((section(".text.entry"))) void _entry(u64 mbi) {
    #ifdef DEBUG
        serial_init();
    #endif

    initialize_memory_manager_from_mbi(mbi);

    // The heap lives in the biggest available memory region, skipping its first MiB
    // and anything used by the kernel image / PMM bitmap. It's capped so the whole
    // heap can be identity mapped by vmm_init(), and reserved so the PMM never hands
    // out its frames.
    {
        u64 region_start = (u64)get_heap_addr();
        u64 region_end   = region_start + get_heap_length();
        u64 heap_start   = region_start + 0x100000;
        if (heap_start < pmm_reserved_end())
            heap_start = pmm_reserved_end();
        // Multiboot tags (ACPI, bootloader name...) are still referenced later on
        u64 mbi_end = mbi + *(u32*)mbi;
        if (mbi < heap_start + KERNEL_HEAP_MAX && mbi_end > heap_start)
            heap_start = mbi_end;
        heap_start = ALIGN(heap_start, 0x1000);

        if (heap_start >= region_end) {
            printc("No memory available for the kernel heap -- halting\n", VGA_COLOR_RED);
            for (;;) halt();
        }

        u64 heap_size = region_end - heap_start;
        if (heap_size > KERNEL_HEAP_MAX)
            heap_size = KERNEL_HEAP_MAX;

        deinitialize_memory_region(heap_start, heap_size);
        kalloc_init(heap_start, heap_size);
    }

    if (!vmm_init()) {
        printc("Vmm_init failed -- halting\n", VGA_COLOR_RED);
        for (;;) halt();
    }

    has_apic = cpu_has_apic();
    global_acpi = acpi_init();

    init_idt();
    irq_install();

    if (has_apic) {
        cli();
        if (lapic_init())
            printf("Setting up LAPIC failed.");
        ioapic_init();
        sti();

        start_pit_timer(PITHZ);
        lapic_timer_start();
        lapic_start_cores();

        #ifdef DEBUG
            #ifdef ACPI_ENABLED
                printc("Enabling ACPI\n", VGA_COLOR_LIGHT_GREY);

                acpi_enable(global_acpi); // Takes 3 seconds
                acpi_aml_init(global_acpi);
            #endif
        #endif
    } else {
        sti(); // The APIC path enables interrupts once the LAPIC/IOAPIC are ready
        // pit_timer_wait_ms() (IDE, e1000...) spins forever if the PIT isn't running
        start_pit_timer(PITHZ);
    }

    register_interrupt_handler(INT_PAGEFAULT, page_fault);
    register_interrupt_handler(INT_INVINS, ud_exception_handler);

    for (int i = 0; i < (sizeof(drivers) / sizeof(drivers[0])); i++) drivers[i]();
    if (has_ps2mouse_support) mouse_init();

    set_layout(PS2_LAYOUTS[0]);

    #ifndef DEBUG
        terminal_clear(TERM_COLOR);
    #else
        printf("\n");
    #endif

    printf("GeckoOS Version %s\n", GECKO_VERSION);
    #ifdef DEBUG
        printf("Booted via %s/Multiboot2.\n", bootloader_info->string);
    #else
        printc("Booted via GRUB/Multiboot2.\n", TERM_COLOR);
    #endif

    kmain();
}

static void init_partitions() {
    /*
        First we create every partition filesystem of every disk
    */
    struct kdrive* drive;
    int drive_index;

    for (drive_index = 0; drive_index < 32; drive_index++) { // Note: Hardcode size
        if (!(drive = get_kdrive(drive_index))) continue;
        partitions_alloc(drive);
    }
}

static struct kdrive* choose_main_drive() {
    struct kdrive* match;
    int drive_index;

    for (drive_index = 0; drive_index < 32; drive_index++) {
        if (!(match = get_kdrive(drive_index))) continue;

        if (IS_DRIVE_DISABLED(match))
            continue;
        break;
    }

    return match;
}

static struct partition* choose_main_partition(struct kdrive* drive) {
    struct partition* partition = drive->partitions.partitions;
    struct partition* comparation;

    for (int i = 0; i < drive->partitions.count; i++) {
        /*
            Choose the biggest partition, checks if it is read only or force writing
            and if it has a filesystem
        */
        comparation = &drive->partitions.partitions[i];

        if ((comparation->size > partition->size) && !comparation->disabled)
            if (!(comparation->flags & PARTITION_FLAG_READ_ONLY) || (comparation->flags & PARTITION_FLAG_FORCE_WRITING))
                    if (comparation->fs && !comparation->disabled)
                        partition = comparation;
    }

    return partition;
}

void kmain() {
    init_partitions();

    struct kdrive* drive = choose_main_drive();
    if (!drive) {
        printf("There is no drive available\n");
        goto loop;
    }

    struct partition* partition = choose_main_partition(drive);
    if (!partition || !partition->fs) {
        printf("There is no partitions in that drive, or we don't support it\n");
        goto loop;
    }

    vfs_fs_create_vfs(partition->fs);

    vfs_devfs_init();
    struct vfs_filesystem* devfs = create_devfs();

    // Set the partition as the root
    vfs_set_leader(partition->fs->vfs);

    // Create /dev in the main filesystem and mount devfs there
    vfs_mkdir_path("/dev");
    vfs_mount("/dev", devfs);

    printf("Filesystem mounted with %s:%s\n", drive->sysname, partition->sysname);

loop:
    printf("\n");
    #ifdef DEBUG
        dprintf("booted up\n");
    #endif

    while (1) {
        printc("gecko> ", PROMPT_COLOR);
        unsigned char buff[512];
        input(buff, 512, TERM_COLOR);
        process_input(buff);
    }
}
