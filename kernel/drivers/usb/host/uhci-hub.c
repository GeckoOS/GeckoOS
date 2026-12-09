#include <sys/errno.h>
#include <drivers/usb/host/uhci-hub.h>
#include <drivers/usb/usb-hub.h>
#include <sys/types.h>
#include <drivers/usb/host/uhci-hcd.h>
#include <terminal/printf.h>
#include <drivers/clock/pit.h>

#define PORT_SIZE   0x02
#define PORT_OFFSET 0x10

#define PORT_RESET_BIT      0x200

#define PORT_RESET_DELAYMS1 100
#define PORT_RESET_DELAYMS2 50

#define PORT_ENABLE_BIT         0x04
#define PORT_ENABLE_RWC_BIT     0x08

// UHCI Port bits

// Change bits
#define USBPORT_C_CONNECTION 0x0002
#define USBPORT_C_ENABLE     0x0008
#define USBPORT_C_OCC        0x0800

// Status bits
#define USBPORT_CCS          0x0001
#define USBPORT_PE           0x0004
#define USBPORT_SUSPEND_BITS 0x1040 /* Resume and suspend bits */
#define USBPORT_OVER_CURRENT 0x0400
#define USBPORT_PR           0x0200
#define USBPORT_LSDA         0x0100 /* Bit 8 (0x0200 is the reset bit) */

/*
    Returns the register offset of a uhci's port (uhci_readw/uhci_writew add io_port themselves,
    returning io_port + offset made them access io_port twice)
    0 If error.
*/
static u16 uhci_get_port_reg(struct uhci_hcd* uhci, u16 port) {
    #ifdef CAUTIOUS
        if (port >= uhci->rh_numports)
            return 0;
    #endif
    return PORT_OFFSET + (PORT_SIZE * port);
}

/*
    Resets a port.
    Returns -1 if an error happened.
*/
int uhci_reset_port(struct uhci_hcd* uhci, u16 port) {
    #ifdef DEBUG
        dprintf("resetting uhci port\n");
    #endif

    const u16 reg = uhci_get_port_reg(uhci, port);
    #ifdef CAUTIOUS
        if (!reg)
            return -1;
    #endif

    u16 data = uhci_readw(uhci, reg); // Was reading the register at offset "port"
    int timeout = 100;

    data |= PORT_RESET_BIT;
    uhci_writew(uhci, reg, data);

    pit_timer_wait_ms(PORT_RESET_DELAYMS1);

    data &= ~PORT_RESET_BIT;
    uhci_writew(uhci, reg, data);

    pit_timer_wait_ms(PORT_RESET_DELAYMS2);

    data |= (PORT_ENABLE_BIT | PORT_ENABLE_RWC_BIT);
    uhci_writew(uhci, reg, data);

    while (!(uhci_readw(uhci, reg) & PORT_ENABLE_BIT) && --timeout) pit_timer_wait_ms(1);
    if (!timeout) {
        #ifdef DEBUG
            dprintf("uhci port failed to reset\n");
        #endif
        return -1;
    }
    return 0;
}

/*
    Software commands for UHCI ports.
    Returns -errno if an error happened, 0 if not.    
*/
int uhci_hub_control(struct uhci_hcd* uhci, u16 typerq, u16 wvalue, u16 windex, char* buf, u16 wlength) {
    if (windex == 0)
        goto err;

    u16 port = windex - 1;
    u16 reg = uhci_get_port_reg(uhci, port);
    enum UHCI_Port_Commands request = (enum UHCI_Port_Commands)typerq;
    u16 rPortStatus, rPortChange;
    u16 status;

    switch (request) {
        case GetPortStatus:
            if (port >= uhci->rh_numports)
			    goto err;

            rPortStatus = rPortChange = 0;
            status = uhci_readw(uhci, reg);

            // Change bits
            if (status & USBPORT_C_CONNECTION)
                rPortChange |= USBPORT_STAT_C_PORT_CONNECTION;
            if (status & USBPORT_C_ENABLE)
                rPortChange |= USBPORT_STAT_C_PORT_ENABLE;
            if (status & USBPORT_C_OCC)
                rPortChange |= USBPORT_STAT_C_PORT_OVER_CURRENT;
            
            // Status bits
            rPortStatus = USBPORT_STAT_POWER;
            if (status & USBPORT_CCS)
                rPortStatus |= USBPORT_STAT_CONNECTION;
            if (status & USBPORT_PE) {
                rPortStatus |= USBPORT_STAT_ENABLE;
                if (status & USBPORT_SUSPEND_BITS)
                    rPortStatus |= USBPORT_STAT_SUSPEND;
            }
            if (status & USBPORT_OVER_CURRENT)
                rPortStatus |= USBPORT_STAT_OVER_CURRENT;
            if (status & USBPORT_PR)
                rPortStatus |= USBPORT_STAT_RESET;
            if (status & USBPORT_LSDA)
                rPortStatus |= USBPORT_STAT_LOW_SPEED;

            #ifdef DEBUG
            ;
                if (rPortChange)
                    dprintf("uhci hub status; {status: %x, change: %x}\n", rPortStatus, rPortChange);
            #endif
                
            #ifdef CAUTIOUS
                if (!buf)
                    return -EINVAL;
            #endif

            (*(u16*)buf) = rPortStatus;
            (*(u16*)(buf + 2)) = rPortChange;

            break;
        case SetPortFeature:
            if (port >= uhci->rh_numports)
			    goto err;

            switch (wvalue) {
                case USB_PORT_FEAT_RESET:
                    uhci_reset_port(uhci, port);

                    break;
                case USB_PORT_FEAT_SUSPEND:
                    #ifdef DEBUG
                        dprintf("unimplemented, fixme\n");
                    #endif
                    break;
                case USB_PORT_FEAT_POWER: // UHCI dosen't implement this
                    break;
                default:
                    #ifdef DEBUG
                        dprintf("unknown port feature: %d\n", wvalue);
                    #endif
                    break;
            }

            break;
        default:
            #ifdef DEBUG
                dprintf("unknown type of request: %d\n", typerq);
            #endif
            goto err;
    }

    return 0;

err:
    return -1;
}
