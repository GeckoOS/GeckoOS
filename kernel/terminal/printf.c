#include <drivers/clock/lapic.h>
#include <drivers/clock/pit.h>
#include <drivers/serial.h>
#include <drivers/vga.h>
#include <sys/types.h>
#define NANOPRINTF_IMPLEMENTATION
#include <terminal/printf.h>
#include <terminal/terminal.h>
#include <stdarg.h>


u8 printf_color = VGA_COLOR_WHITE;
static void wrapper(int c, void *ctx) {
  (void)ctx;
  putchar(c, printf_color);
}

void set_printf_color(u8 color) { printf_color = color; }

int printf(const char *fmt, ...) {
    va_list a;
    va_start(a, fmt);
    int r = npf_vpprintf(wrapper, NULL, fmt, a);
    va_end(a);
    return r;
}

#ifdef SERIAL_ENABLED
#   ifdef DEBUG
        static void debug_wrapper(int c, void *ctx) {
            (void)ctx;
            serial_putc(c);
        }

        int debug_printf(const char* function_name, const char *fmt, ...) { // Prints to serial instead of framebuffer
            if (function_name)
                debug_printf(NULL, "[%lluMS, %llu] %s: ", pit_timer, lapic_timer_tick, function_name);

            va_list a;
            va_start(a, fmt);
            int r = npf_vpprintf(debug_wrapper, NULL, fmt, a);
            va_end(a);

            if (function_name)
                debug_wrapper('\r', NULL);

            return r;
        }
#   endif
#endif

int snprintf(char *restrict buf, size_t siz, const char *restrict fmt, ...) {
    va_list a;
    va_start(a, fmt);
    int r = npf_vsnprintf(buf, siz, fmt, a);
    va_end(a);
    return r;
}

char* get_guid_text(u128 guid) {
    static char buffer[40];

    snprintf(buffer, 39, "%08llX-%04llX-%04llX-%04llX-%012llX",
        (u64)((guid.high >> 32) & 0xFFFFFFFF),
        (u64)((guid.high >> 16) & 0xFFFF),
        (u64)(guid.high & 0xFFFF),
        (u64)((guid.low >> 48) & 0xFFFF),
        (u64)(guid.low & 0xFFFFFFFFFFFF)
    );

    return buffer;
}
