#include <sys/types.h>

#ifdef DEBUG
#   include <terminal/printf.h>
#endif

void outb(u16 port, u8 val) {
    asm volatile ("outb %0, %1" : : "a"(val), "Nd"(port));
}

void outw(u16 port, u16 val) {
    asm volatile ("outw %0, %1" : : "a"(val), "Nd"(port));
}

void outl(u16 port, u32 val) {
    asm volatile ("outl %0, %1" : : "a"(val), "Nd"(port));
}

u8 inb(u16 port) {
    u8 ret;
    asm volatile ("inb %1, %0" : "=a"(ret) : "Nd"(port));
    return ret; 
}

u16 inw(u16 port) {
    u16 ret;
    asm volatile ("inw %1, %0" : "=a"(ret) : "Nd"(port));
    return ret;
}

u32 inl(u16 port) {
    u32 ret;
    asm volatile ("inl %1, %0" : "=a"(ret) : "Nd"(port));
    return ret;
}

void insl(u16 port, void *buffer, u32 count) {
    asm volatile (
        "cld\n"
        "rep insl"
        : "+D"(buffer), "+c"(count)
        : "d"(port)
        : "memory"
    );
}

#ifdef DEBUG
    void dprint_regs() {
        unsigned long rax, rbx, rcx, rdx;
        unsigned long rsi, rdi, rbp, rsp;
        unsigned long r8, r9, r10, r11;
        unsigned long r12, r13, r14, r15;
        unsigned long rip;

        asm volatile(
            "mov %%rax, %0\n\t"
            "mov %%rbx, %1\n\t"
            "mov %%rcx, %2\n\t"
            "mov %%rdx, %3\n\t"
            "mov %%rsi, %4\n\t"
            "mov %%rdi, %5\n\t"
            "mov %%rbp, %6\n\t"
            "mov %%rsp, %7\n\t"
            "mov %%r8,  %8\n\t"
            "mov %%r9,  %9\n\t"
            "mov %%r10, %10\n\t"
            "mov %%r11, %11\n\t"
            "mov %%r12, %12\n\t"
            "mov %%r13, %13\n\t"
            "mov %%r14, %14\n\t"
            "mov %%r15, %15\n\t"
            "lea 0f(%%rip), %%rax\n\t"
            "0:\n\t"
            "mov %%rax, %16\n\t"
            : "=m"(rax), "=m"(rbx), "=m"(rcx), "=m"(rdx),
            "=m"(rsi), "=m"(rdi), "=m"(rbp), "=m"(rsp),
            "=m"(r8), "=m"(r9), "=m"(r10), "=m"(r11),
            "=m"(r12), "=m"(r13), "=m"(r14), "=m"(r15),
            "=m"(rip)
            :
            : "rax", "memory"
        );

        dprintf(" -- Registers dump -- \n");
        dprintf("RAX: 0x%016lx\n", rax);
        dprintf("RBX: 0x%016lx\n", rbx);
        dprintf("RCX: 0x%016lx\n", rcx);
        dprintf("RDX: 0x%016lx\n", rdx);
        dprintf("RSI: 0x%016lx\n", rsi);
        dprintf("RDI: 0x%016lx\n", rdi);
        dprintf("RBP: 0x%016lx\n", rbp);
        dprintf("RSP: 0x%016lx\n", rsp);
        dprintf("R8:  0x%016lx\n", r8);
        dprintf("R9:  0x%016lx\n", r9);
        dprintf("R10: 0x%016lx\n", r10);
        dprintf("R11: 0x%016lx\n", r11);
        dprintf("R12: 0x%016lx\n", r12);
        dprintf("R13: 0x%016lx\n", r13);
        dprintf("R14: 0x%016lx\n", r14);
        dprintf("R15: 0x%016lx\n", r15);
        dprintf("RIP: 0x%016lx\n", rip);
        dprintf(" -- Registers dump end -- \n");
    }
#endif