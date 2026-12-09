
#include <drivers/clock/lapic.h>
#include <drivers/ps2mouse.h>
#include <drivers/ps2.h>
#include <arch/x86_64/irq.h>
#include <drivers/vga.h>
#include <gk/io.h>
#include <terminal/printf.h>
#include <terminal/terminal.h>
#include <sys/std.h>
#include <stdbool.h>
#include <sys/types.h>

int g_mouse_x_pos = 0, g_mouse_y_pos = 0;
MOUSE_STATUS g_status;

int mouse_getx() { return g_mouse_x_pos; }

int mouse_gety() { return g_mouse_y_pos; }

void mouse_wait(bool type)
{
    u32 time_out = 100000;
    if (type == false) {
        // suspend until status is 1
        while (time_out--) {
            if ((inb(PS2_CMD_PORT) & 1) == 1) {
                return;
            }
        }
        return;
    } else {
        while (time_out--) {
            if ((inb(PS2_CMD_PORT) & 2) == 0) {
                return;
            }
        }
    }
}

// Writes mouse data to the port and waits for the acknowledge
u8 mouse_write(u8 data)
{
    // sending write command
    mouse_wait(true);
    outb(PS2_CMD_PORT, MOUSE_CMD_CMD);
    u8 ack = mouse_read();
    // printf("%x",ack);

    mouse_wait(true);
    // finally write data to port
    outb(PS2_DATA_PORT, data);
    ack = mouse_read();

    return ack;
}

// Reads mouse data from the port, waiting for it to be available
u8 mouse_read()
{
    mouse_wait(false);
    return inb(PS2_DATA_PORT);
}

void get_mouse_status(char status_byte, MOUSE_STATUS *status)
{
    memset(status, 0, sizeof(MOUSE_STATUS));
    if (status_byte & 0x01)
        status->left_button = 1;
    if (status_byte & 0x02)
        status->right_button = 1;
    if (status_byte & 0x04)
        status->middle_button = 1;
    if (status_byte & 0x08)
        status->always_1 = 1;
    if (status_byte & 0x10)
        status->x_sign = 1;
    if (status_byte & 0x20)
        status->y_sign = 1;
    if (status_byte & 0x40)
        status->x_overflow = 1;
    if (status_byte & 0x80)
        status->y_overflow = 1;
}

void print_mouse_info()
{
    // console_gotoxy(0, 0);
    printf("Mouse Demo X: %d, Y: %d\n", g_mouse_x_pos, g_mouse_y_pos);
    if (g_status.left_button) {
        printf("Left button clicked");
    }
    if (g_status.right_button) {
        printf("Right button clicked");
    }
    if (g_status.middle_button) {
        printf("Middle button clicked");
    }
}
static u8 mouse_cycle = 0;
static u8 mouse_byte[4];
void mouse_handler(registers_t *r)
{
    static u8 mouse_cycle = 0;
    static char mouse_byte[4];

    switch (mouse_cycle) {
    case 0:
        mouse_byte[0] = mouse_read(); // get buttons
        get_mouse_status(mouse_byte[0], &g_status);
        mouse_cycle++;

        return;
    case 1: {
        mouse_byte[1] = mouse_read();
        mouse_cycle++;
        return;
    }
    case 2: {
        mouse_byte[2] = mouse_read();
        mouse_cycle++;
        return;
    }
    case 3: {
        mouse_byte[3] = mouse_read();
        // printf("Raw Byte 3: %u (0x%02X)\n", mouse_byte[3], mouse_byte[3]);
        mouse_cycle++;
        break;
    }
    }
    //*0.15;//sensibility  modifided from posistion moved
    g_mouse_x_pos = g_mouse_x_pos + mouse_byte[1];
    // here otherwise strange things happen
    g_mouse_y_pos = g_mouse_y_pos - mouse_byte[2]; //*0.15;

    if (g_mouse_x_pos < 0)
        g_mouse_x_pos = 0;
    if (g_mouse_y_pos < 0)
        g_mouse_y_pos = 0;
    if (g_mouse_x_pos >= VGA_TEXT_WIDTH) // == WIDTH was let through (one past the last column)
        g_mouse_x_pos = VGA_TEXT_WIDTH - 1;
    if (g_mouse_y_pos >= VGA_TEXT_HEIGHT)
        g_mouse_y_pos = VGA_TEXT_HEIGHT - 1;

    mouse_cycle = 0;

    // store data a write a callback so that we can overwrite the behaviour of
    // the handler without modifying IDT
    mouse_event_data_t md;
    // it s a bitmask with buttons can be simplified witha  high level handler
    // something like that is above
    md.buttons    = mouse_byte[0];
    md.event_type = 0; // Move mouse
    md.x          = g_mouse_x_pos;
    md.y          = g_mouse_y_pos;
    md.scroll     = (i8)mouse_byte[3];
    // printf("%x", md.scroll);
    if (mouse_event_run != NULL) {
        // Call the registered callback function
        mouse_event_run(md);
    } else {
        printf("No callback registered\n");
    }
    // No EOI here: apic_irq_handler/nonapic_irq_handler already send it (and without an
    // APIC this wrote through a NULL lapic pointer)
}

/**
 * available rates 10, 20, 40, 60, 80, 100, 200
 */

void set_mouse_rate(u8 rate)
{
    u8 status;
    mouse_wait(true);
    outb(PS2_CMD_PORT, MOUSE_CMD_CMD);
    u8 ack = mouse_read();

    outb(PS2_DATA_PORT, MOUSE_CMD_SAMPLE_RATE);
    status = mouse_read();
    if (status != MOUSE_ACKNOWLEDGE) {
        printf("error: failed to send mouse sample rate command\n");
        return;
    }
    mouse_wait(true);
    outb(PS2_CMD_PORT, MOUSE_CMD_CMD);
    ack = mouse_read();

    outb(PS2_DATA_PORT, rate);
    status = mouse_read();
    if (status != MOUSE_ACKNOWLEDGE) {
        printf("error: failed to send mouse sample rate data\n");
        return;
    }
}

void mouse_init()
{
    u8 status;
    u8 ack; // acknowledge byte
    u8 mouse_id;
    g_mouse_x_pos = 5;
    g_mouse_y_pos = 2;

    printc("Initializing mouse...\n", VGA_COLOR_LIGHT_GREY);

    // enable mouse device
    // the ps2_init covers this
    mouse_wait(true);
    outb(PS2_CMD_PORT, MOUSE_CMD_CMD);
    ack = mouse_read();
    outb(PS2_CMD_PORT, 0xA8);

    // outb(MOUSE_DATA_PORT, 0xF5);

    // print mouse id

    ack = mouse_write(MOUSE_CMD_MOUSE_ID);
    // printf("0x%x",ack);
    if (ack != MOUSE_ACKNOWLEDGE) {
        // crash or something
        set_printf_color(VGA_COLOR_LIGHT_RED);
            printf("Mouse not connected\n");
    } else {
        mouse_id = mouse_read();
        set_printf_color(VGA_COLOR_DARK_GREY);
            printf("Mouse id: 0x%x\n", mouse_id);
    } set_printf_color(VGA_COLOR_WHITE);

    // mouse id will change if it has more buttons after  sending some random
    //* packages for some reasone the sequence for scroll whell is 200 100 80
    // and
    // for buttons it is 200 200 80

    // magic sequence hate this shit
    mouse_wait(true);
    set_mouse_rate(200);
    mouse_wait(true);
    set_mouse_rate(100);
    mouse_wait(true);
    set_mouse_rate(80);

    ack = mouse_write(MOUSE_CMD_MOUSE_ID);
    if (ack == MOUSE_ACKNOWLEDGE) {
        mouse_wait(true);
        mouse_id = mouse_read();
        set_printf_color(VGA_COLOR_DARK_GREY);
            printf("Mouse has accepted it has whell %d\n", mouse_id);
    } else {
        set_printf_color(VGA_COLOR_RED);
            printf("Mouse renounces his whell %d\n", mouse_id);
    } set_printf_color(VGA_COLOR_WHITE);
    //* activating buttons
    mouse_wait(true);
    set_mouse_rate(200);

    mouse_wait(true);
    set_mouse_rate(200);
    mouse_wait(true);

    set_mouse_rate(80);
    ack = mouse_write(MOUSE_CMD_MOUSE_ID);
    if (ack == MOUSE_ACKNOWLEDGE) {
        mouse_id = mouse_read();
        set_printf_color(VGA_COLOR_DARK_GREY);
            printf("Mouse has accepted it has buttons %d\n", mouse_id);
    } else {
        set_printf_color(VGA_COLOR_LIGHT_RED);
            printf("Mouse renounces his buttons %d\n", mouse_id);
    } set_printf_color(VGA_COLOR_WHITE);
    status = mouse_read();
    // outb(MOUSE_DATA_PORT, MOUSE_CMD_RESOLUTION);
    // outb(MOUSE_DATA_PORT, 0);

    // enable the interrupt
    mouse_wait(true);
    outb(PS2_CMD_PORT, 0x20);
    mouse_wait(false);
    // get and set second bit
    status = (inb(PS2_DATA_PORT) | 2);
    // write status to port
    mouse_wait(true);
    outb(PS2_CMD_PORT, PS2_DATA_PORT);
    mouse_wait(true);
    outb(PS2_DATA_PORT, status);

    // set mouse to use default settings
    mouse_write(MOUSE_CMD_SET_DEFAULTS);
    status = mouse_read();
    if (status != MOUSE_ACKNOWLEDGE) {
        set_printf_color(VGA_COLOR_RED);
            printf("error: failed to set default mouse settings\n");
        set_printf_color(VGA_COLOR_WHITE);
        return;
    }

    // enable packet streaming to receive
    mouse_write(MOUSE_CMD_ENABLE_PACKET_STREAMING);
    status = mouse_read();
    if (status != MOUSE_ACKNOWLEDGE) {
        set_printf_color(VGA_COLOR_RED);
            printf("error: failed to enable mouse packet streaming\n");
        set_printf_color(VGA_COLOR_WHITE);
        return;
    }

    // set mouse handler
    irq_install_handler(12, mouse_handler,0);
}

void register_mouse_callback(mouse_event_callback callback)
{ mouse_event_run = callback; }

void simulate_mouse_event(mouse_event_data_t md)
{
    if (mouse_event_run != NULL) {
        // Call the registered callback function
        mouse_event_run(md);
    } else {
        printf("No mouse callback registered\n");
    }
}
