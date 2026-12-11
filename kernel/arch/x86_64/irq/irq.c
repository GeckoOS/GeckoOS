#include <drivers/acpi/acpi-driver.h>
#include <drivers/apic/ioapic.h>
#include <drivers/clock/lapic.h>
#include <arch/x86_64/idt.h>
#include <arch/x86_64/isr.h>
#include <gk/io.h>
#include <sys/types.h>
#include <terminal/printf.h>
#include <terminal/terminal.h>

extern void irq_common_stub();
#define MAX_IRQS 223

/* I think the IRQ is causing a general protection fault at boot, but it only happens sometimes */

extern void (*irq_stub_table[MAX_IRQS])(void);
isr_t irq_routines_table[MAX_IRQS][3];

int irq_install_handler(int irq, isr_t handler, int flags) {
    if (cpu_has_apic()) {
        if (global_acpi) {
            for (int i = 0; i < 10; i++) {
                const struct madt_iso* iso = global_acpi->isos[i];
                if (!iso) break; // Unused slots are NULL
                if (iso->irq == irq) {
                    irq = iso->gsi;
                    flags = iso->flags;
                    break;
                }
            }
        }

        if (irq < 0 || irq >= MAX_IRQS) return -1;
        ioapic_redirect_irq(irq, irq + 32, flags);
    }

    if (irq < 0 || irq >= MAX_IRQS) return -1;

    for (int free = 0; free < 3; free++) { // Only 3 handlers per IRQ
        if (irq_routines_table[irq][free]) continue;
        irq_routines_table[irq][free] = handler;
        return free;
    }

    return -1;
}

void irq_uninstall_handler(int irq, int index) {
    if (irq < 0 || irq >= MAX_IRQS || index < 0 || index >= 3) return;
    irq_routines_table[irq][index] = 0;
}

void (*irq_handler)(registers_t*);
void apic_irq_handler(registers_t *regs) {
    int irq = regs->int_no - 32;
    for (int i = 0; i < 3; i++) {
        if (irq_routines_table[irq][i]) {
            ((isr_t)(irq_routines_table[irq][i]))(regs);
        }
    }
    lapic_write(0xB0, 0);
}
void nonapic_irq_handler(registers_t *regs) {
    if (regs->int_no >= 40)
        outb(0xA0, 0x20);
    outb(0x20, 0x20);

    int irq = regs->int_no - 32;
    for (int i = 0; i < 3; i++)
        if (irq_routines_table[irq][i])
            ((isr_t)(irq_routines_table[irq][i]))(regs);
}

extern bool has_apic;
void irq_install() {
    for (int i = 32; i < 254; i++)
        idt_set_gate(i, (u64)irq_stub_table[i-32], 0x08, 0x8E);
    if (has_apic) {
        irq_routines_table[16][0] = (isr_t)lapic_timer_handler;
        irq_handler = apic_irq_handler;
    } else
        irq_handler = nonapic_irq_handler;
}
