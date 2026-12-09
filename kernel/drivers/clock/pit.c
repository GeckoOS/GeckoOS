#include <drivers/clock/pit.h>
#include <gk/io.h>
#include <arch/x86_64/irq.h>
#include <scheduler/process.h>
#include <sys/types.h>
#include <terminal/printf.h>

volatile u64 pit_timer;

static void timer_irq(registers_t* _) {
    pit_timer++;

    switch_task();
}

void start_pit_timer(u32 frequency) {
    irq_install_handler(0, timer_irq, 0);

    u32 divisor = 1193180 / frequency;

    outb(0x43, 0x34);

    u8 l = (u8)(divisor & 0xFF);
    u8 h = (u8)((divisor >> 8) & 0xFF);

    outb(0x40, l);
    outb(0x40, h);
}

unsigned read_pit_count(void) {
	unsigned count = 0;
	u64 flags;

	// Save the interrupt flag instead of leaving interrupts disabled forever
	asm volatile("pushfq; pop %0; cli" : "=r"(flags) : : "memory");

	outb(0x43, 0b0000000);

	count = inb(0x40);
	count |= inb(0x40) << 8;

	if (flags & 0x200) sti();

	return count;
}

void pit_timer_wait_ms(u32 ms) { /* PITHZ is 1s */
    u64 eticks = pit_timer + ms;

    while(pit_timer < eticks)
        halt();
}
