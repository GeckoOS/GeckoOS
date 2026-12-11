/*
    License Identifier: GPL-3.0

    (C) Copyright 2026 Pumpkicks
*/

#include <drivers/usb/host/uhci-hcd.h>
#include <drivers/interfaces/uhci.h>
#include <drivers/pci.h>
#include <drivers/clock/pit.h>
#include <drivers/usb/hcd.h>
#include <drivers/usb/host/uhci-hub.h>
#include <drivers/usb/usb-hub.h>
#include <mem/mmu.h>
#include <sys/std.h>
#include <gk/io.h>
#include <sys/types.h>
#include <terminal/printf.h>
#include <terminal/terminal.h>
#include <mem/physical_mem.h>

u8 uhci_readb(const struct uhci_hcd *hcd, u16 offset) {
    return inb(hcd->io_port + offset);
}
u16 uhci_readw(const struct uhci_hcd *hcd, u16 offset) {
    return inw(hcd->io_port + offset);
}
u32 uhci_readl(const struct uhci_hcd *hcd, u16 offset) {
    return inl(hcd->io_port + offset);
}
void uhci_writeb(const struct uhci_hcd *hcd, u16 offset, u8 data) {
    outb(hcd->io_port + offset, data);
}
void uhci_writew(const struct uhci_hcd *hcd, u16 offset, u16 data) {
    outw(hcd->io_port + offset, data);
}
void uhci_writel(const struct uhci_hcd *hcd, u16 offset, u32 data) {
    outl(hcd->io_port + offset, data);
}

void uhci_generic_reset_hc(struct uhci_hcd *uhci) {
    uhci_writew(uhci, USBCMD, CMD_HCRESET);
    pit_timer_wait_ms(15);

    if (uhci_readw(uhci, USBCMD) & CMD_HCRESET)
        pretty_printf("dev didn't restarted\n")

    uhci_writew(uhci, USBCMD, 0);
    uhci_writew(uhci, USBINTR, 0);
}

static void configure_hc(struct uhci_hcd* hcd) {
    if (!hcd->frame_list_dma)
        printf("configure_hc: frame_list_dma is null\n");

    uhci_writeb(hcd, SOFMOD, 0x40); // 0x40 as the default length
    uhci_writel(hcd, FRBASE, (u32)(size_t)hcd->frame_list_dma); // setting the framelist dma into the controller
    uhci_writew(hcd, FRNUM, hcd->frame_number & UHCI_MAX_SOF_NUM);
}

static void uhci_get_frame_number(struct uhci_hcd* hcd) {
    if (!hcd->is_stopped)
        hcd->frame_number += (uhci_readw(hcd, FRNUM) - hcd->frame_number) & (UHCI_NUMFRAMES - 1);
}

static void start_rh(struct uhci_hcd* hcd) {
    hcd->is_stopped = 0;

    // Something about Aspeed, TODO: add later (or just copy)
    uhci_writew(hcd, USBCMD, CMD_RS | CMD_CF | CMD_MAXP);
    uhci_writew(hcd, USBINTR, INTR_IOCE | INTR_TIE | INTR_RIE | INTR_SPIE);
    uhci_writew(hcd, USBSTS, 0x00FF);
}

static void suspend_rh(struct uhci_hcd* hcd, enum uhci_rh_state new_state) {
    int int_en = INTR_RIE, egsm_en = CMD_EGSM, wakeup_available = 1;

    uhci_writew(hcd, USBINTR, int_en);
    uhci_writew(hcd, USBCMD, egsm_en | CMD_CF);

    pit_timer_wait_ms(25);

    if (!(uhci_readw(hcd, USBSTS) & STS_HCHALT)) {
        hcd->rh_state = UHCI_RH_SUSPENDED;
        return;
    }
    hcd->rh_state = new_state;
}

static void wakeup_rh(struct uhci_hcd* hcd) {
    if (hcd->rh_state == UHCI_RH_SUSPENDED) {
        u16 egsm = uhci_readw(hcd, USBCMD) & CMD_EGSM;

        hcd->rh_state = UHCI_RH_RESUMING;
        uhci_writew(hcd, USBCMD, CMD_FGR | CMD_CF | egsm);
        pit_timer_wait_ms(20);

        uhci_writew(hcd, USBCMD, CMD_CF);
        pit_timer_wait_ms(4);

        if (uhci_readw(hcd, USBCMD) & CMD_FGR)
            pretty_printf("the uhci controller dosen't want to sleep yet")
    }

    start_rh(hcd);
    hcd->rh_state = UHCI_RH_RUNNING;
}

static int count_rh_ports(struct uhci_hcd* hcd) {
    int ports;
    for (ports = 0; ports < 7; ports++) {
        u16 reg = PORTSC1 + (sizeof(u16) * ports);
        u16 port = uhci_readw(hcd, reg);

        if (!(port & 0x0080) || port == 0xFFFF) break;
    }

    return ports;
}

int uhci_start(struct hcd* hcd) {
    struct uhci_hcd* uhci = (struct uhci_hcd*)hcd;
    if (!uhci) return -1; // uhci_create failed

    uhci_generic_reset_hc(uhci);
    configure_hc(uhci);
    uhci->is_initialized = 1;
    start_rh(uhci);

    uhci->rh_numports = count_rh_ports(uhci);
    #ifdef DEBUG
        dprintf("uhci with %d detected ports\n", uhci->rh_numports);
    #endif

    uhci_hub_control(uhci, SetPortFeature, USB_PORT_FEAT_RESET, 1, 0, 0);

    uhci->rh_numports = count_rh_ports(uhci);

    return 0;
}

struct hcd* uhci_create(struct pci_dev* dev) {
    struct uhci_hcd* uhci = kmalloc(sizeof(struct uhci_hcd));
    if (!uhci) return NULL;
    memset(uhci, 0, sizeof(struct uhci_hcd));

    uhci->dev = dev;
    uhci->io_port = dev->get_base_memory(dev, 4) & ~0xF;

    // Someday we will have proper DMA functions...
    // The frame list must be page aligned: rounding a 4 KiB kmalloc pointer up to 4 KiB wrote
    // past the end of the allocation, so take a whole (identity mapped) page instead
    uhci->frame_list_dma = allocate_blocks(1);
    if (uhci->frame_list_dma) {
        // Every entry starts as "terminate" (bit 0); zeroed entries point the HC at address 0
        for (int i = 0; i < 1024; i++)
            ((u32*)uhci->frame_list_dma)[i] = 1;
    }
    uhci->td_pool = (void*)ALIGN((u64)kmalloc(ALIGN(16 * sizeof(struct uhci_td), 16)), 16);
    uhci->qh_pool = (void*)ALIGN((u64)kmalloc(ALIGN(16 * sizeof(struct uhci_qh), 16)), 16);

    if (!uhci->frame_list_dma || !uhci->td_pool || !uhci->qh_pool) {
        printf("failed to create dma pools\n");

        #ifdef DEBUG
            dprintf("uhci->frame_list_dma: %p\n", uhci->frame_list_dma);
            dprintf("uhci->td_pool: %p\n", uhci->td_pool);
            dprintf("uhci->qh_pool: %p\n", uhci->qh_pool);
        #endif

        return NULL;
    }

    #ifdef DEBUG
        dprintf("uhci device created (i/o port: 0x%x)\n", uhci->io_port);
    #endif

    return (struct hcd*)uhci;
}
