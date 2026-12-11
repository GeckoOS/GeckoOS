#pragma once

#include <sys/types.h>
#include <drivers/acpi/acpi-driver.h>

struct hpet
{
    struct acpi_header header;
    u8 hardware_rev_id;
    u8 comparator_count : 5;
    u8 counter_size : 1;
    u8 reserved : 1;
    u8 legacy_replacement : 1;
    u16 pci_vendor_id;
    struct acpi_gas address;
    u8 hpet_number;
    u16 minimum_tick;
    u8 page_protection;
} __attribute__((packed));

void hpet_init(struct hpet* hpet);