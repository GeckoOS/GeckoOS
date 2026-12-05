#include <drivers/apic/lapic.h>
#include <drivers/drives.h>
#include <drivers/hid/keyboard.h>
#include <drivers/hid/keyboard_scancode.h>
#include <drivers/input.h>
#include <drivers/pit.h>
#include <drivers/usb.h>
#include <fs/vfs.h>
#include <scheduler/process.h>
#include <sys/errno.h>
#include <commands.h>
#include <colors.h>
#include <drivers/ps2keyboard.h>
#include <drivers/serial.h>
#include <layouts/kb_layouts.h>
#include <terminal/terminal.h>
#include <gk_lang/gk.h>
#include <mem/mmu.h>
#include <sys/std.h>
#include <fs/fs.h>
#include <fs/types/fat32.h>
#include <sys/types.h>
#include <drivers/pci.h>
#include <stdbool.h>
#include <net/net.h>
#include <net/icmp.h>
#include <net/arp.h>
#include <drivers/e1000.h>
#include <boot/multiboot2.h>

extern u32 memsize_grub;

// Command table
static Command commands[] = {
    // --- system / info ---
    { "help",         cmd_help         },
    { "hello",        cmd_hello        },
    { "contributors", cmd_contributors },
    { "clear",        cmd_clear        },
    { "version",      cmd_version      },
    { "chars",        cmd_chars        },
    { "uptime",       cmd_uptime       },
    { "meminfo",      cmd_meminfo      },
    { "lspci",        cmd_lspci        },
    {"showdrives",    cmd_showdrives   },
    {"mounts",       cmd_mounts       },
    // --- keyboard ---
    { "setkeyswe",    cmd_setkeyswe    },
    { "setkeyus",     cmd_setkeyus     },
    { "setkeyuk",     cmd_setkeyuk     },
    // --- timer / power ---
    { "sleep",        cmd_sleep5       },
    { "reboot",       cmd_reboot       },
    { "ticks",        cmd_print_ticks  },
    // --- scripting ---
    { "gk",           cmd_gk           },
    // --- filesystem ---
    { "fsmount",      cmd_fsmount      },
    { "ls",           cmd_ls           },
    { "cat",          cmd_cat          },
    { "fsinfo",       cmd_fsinfo       },
    { "touch",        cmd_touch        },
    { "rm",           cmd_rm           },
    { "cp",           cmd_cp           },
    { "mv",           cmd_mv           },
    { "mkdir",        cmd_mkdir        },
    { "echo",         cmd_echo         },
    { "write",        cmd_write        },
    { "runelf",       cmd_runelf       },
    { "cd",           cmd_cd           },
    // --- network ---
    { "ping",         cmd_ping         },
    // --- proccess ---
    { "processes",    cmd_processes    },
    // --- external devices (usb) ----
    { "lsusb",        cmd_show_usb     },
    { "showusbs",     cmd_show_usb_info},
};

static int num_commands = sizeof(commands) / sizeof(commands[0]);

static const char* help_lines[] = {
    "--- System ---",
    "help        - Show this message",
    "hello       - Say hello",
    "contributors- List contributors",
    "clear       - Clear the screen",
    "version     - OS version",
    "chars       - Print available characters",
    "uptime      - Show system uptime (ticks)",
    "meminfo     - Show memory info",
    "lspci       - List PCI devices",
    "",
    "--- Keyboard ---",
    "setkeyswe   - Swedish QWERTY layout",
    "setkeyus    - US QWERTY layout",
    "setkeyuk    - UK QWERTY layout",
    "",
    "--- Timer / Power ---",
    "sleep       - Sleep 5 seconds",
    "ticks       - Print timer tick count",
    "reboot      - Reboot",
    "",
    "--- Scripting ---",
    "gk          - GK scripting language (demo)",
    "gk <file>   - Run a .gk script from the FS",
    "",
    "--- FAT32 Filesystem ---",
    "fsmount     - Mount the FAT32 data disk (fat32.img)",
    "ls          - List files in root directory",
    "cat         - Read and display a file",
    "fsinfo      - Show volume info (label, size, clusters)",
    "touch       - Create a new file with content",
    "rm          - Delete a file",
    "cp          - Copy a file to a new name",
    "mv          - Move/rename a file",
    "mkdir       - Create a new directory",
    "echo        - Print text to screen",
    "write       - Append text to an existing file",
    "runelf      - Runs an ELF file",
    "showdrives  - Show the connected drives",
    "mounts      - Show the mount points",
    "cd          - Change directory",
    "",
    "--- Network ---",
    "ping <ip>   - Ping an IP address (e.g. ping 10.0.2.2)",
    "",
    "--- USB ---",
    "lsusb       - Show connected supported devices (UHCI Controllers)",
    "showusbs    - Show connected supported devices info (USB Descriptor)",
    0
};

#define SPACE_SC 0x39

// This file will be useless if someone implements elfs, but at least this file if very good to debug
struct dentry actual_path;

static void cmd_help(u8 color) {
    int num_lines = 0;
    while (help_lines[num_lines] != 0) num_lines++;

    int rows = 20;
    int pages = (num_lines + rows - 1) / rows;
    int page = 0;

    while (1) {
        terminal_clear(color);
        int start = page * rows;
        int end = start + rows;
        if (end > num_lines) end = num_lines;

        for (int i = start; i < end; i++) {
            if (help_lines[i][0] == '-') {
                printc((char*)help_lines[i], VGA_COLOR_LIGHT_CYAN);
            } else if (help_lines[i][0] == '\0') {
                printc("\n", color);
            } else {
                printc((char*)help_lines[i], color);
            }
            printc("\n", color);
        }

        if (pages > 1)
            printf("\n[Space: next page  Enter: exit]  Page %d/%d\n", page + 1, pages);

        while (1) {
            scancode_t sc = get_scancode();
            if (sc & 0x80) continue;
            if (sc == 0) continue;
            if ((sc == ENTER_SC) || (sc == KEY_ENTER)) return;
            if (pages <= 1) return;   /* single page: any key exits */
            if ((sc == SPACE_SC) || (sc == KEY_SPACE)) {
                page = (page + 1) % pages;
                break;
            }
        }
    }
}

static void cmd_hello(u8 color) {
    printc("\nHello, world!\n", color);
}

static void cmd_contributors(u8 color) {
    printc("\n--- Contributors ---\n", color);
    printc("Ember2819 - Founder\n", BOLD_COLOR);
    printc("Sifi11\n", color);
    printc("Crim\n", color);
    printc("CheeseFunnel23\n", color);
    printc("bonk enjoyer/dorito girl\n", BOLD_COLOR);
    printc("KaleidoscopeOld5841\n", color);
    printc("billythemoon\n", color);
    printc("TheGirl790\n", color);
    printc("kotofyt\n", color);
    printc("xtn59\n", color);
    printc("c-bass\n", color);
    printc("u/EastConsequence3792\n", color);
    printc("MorganPG1\n", color);
    printc("Zorx555\n", color);
    printc("mckaylap2304\n", color);
    printc("TheOtterMonarch\n", color);
    printc("codecrafter01001\n", color);
    printc("Pumpkicks\n", color);
    printc("DarkThemeGeek\n", color);
    printc("nfoxers\n", color);
}

static void cmd_setkeyswe(u8 color) {
    set_layout(PS2_LAYOUTS[1]);
    printc("\nKeyboard layout set to Swedish QWERTY\n", color);
}

static void cmd_setkeyus(u8 color) {
    set_layout(PS2_LAYOUTS[0]);
    printc("\nKeyboard layout set to US QWERTY\n", color);
}

static void cmd_setkeyuk(u8 color) {
    set_layout(PS2_LAYOUTS[2]);
    printc("\nKeyboard layout set to UK QWERTY\n", color);
}

static void cmd_clear(u8 color) {
    terminal_clear(color);
}

static void cmd_version(u8 color) {
    printc("\nGeckoOS v2.0 (GRUB/Multiboot2)\n", color);
}

static void cmd_chars(u8 color) {
    printc("\n\n  ", color);
    for (int i = 1; i < 256; i++) {
        if (i == 9 || i == 10) {
            printc(" ", color);
        } else {
            char c = i;
            putchar(c, color);
        }
        printc(" ", color);
        if ((i+1)%16 == 0) printc("\n", color);
    }
    printc("\n", color);
}

static void cmd_sleep5(u8 color) {
    printf("\nSleeping for 5 seconds...\n");
    pit_timer_wait_ms(PITHZ * 5);
    printf("Done!\n");
}

static void cmd_reboot(u8 color) {
    printf("\nRebooting...");
    printf("There isn't a function to reboot yet\n");
    printf("Please imagine that we rebooted it\n");
}

static void cmd_print_ticks(u8 color) {
    printf("\nLapic tick: %llu\n", lapic_timer_tick);
    printf("PIT tick: %llu\n", pit_timer);
}

static void cmd_fsmount(u8 color) {
    printc("\n", color);
    for (int i = 0; i < 32; i++) { // Note: Hardcode size
        struct kdrive_t* drive = get_kdrive(i);
        if (!drive) continue;

        printf("Trying drive %d\n", i);
        if (fsmount(drive) == 0) return; // fsmount returns 0 on success
    }
    printf("No drive could be mounted\n");
}

static void cmd_ls(u8 color) {
    struct fs_entries_t entries;
    int i;
    printc("\n", color);
    if (!fss[actual_fs]) { printf("Not mounted\n"); return; }
    entries = fss[actual_fs]->root_dir.get_entries(&fss[actual_fs]->root_dir);

    for (i = 0; i < (int)entries.count; i++) {
        switch(entries.entries[i].type) {
        case ENTRY_FILE:      printc("[FILE] ", VGA_COLOR_LIGHT_GREEN); break;
        case ENTRY_DIRECTORY: printc("[DIR]  ", VGA_COLOR_LIGHT_BLUE);  break;
        default: break;
        }
        printc(entries.entries[i].dir.name, color);
        printc("\n", color);
    }
    kfree(entries.entries);
}

static void cmd_cat(u8 color) {
    u8 path[PATH_MAX];

    printc("\nEnter path: ", color);
    input(path, PATH_MAX, color);
    printc("\n", color);

    int ret;
    
    struct vfs_inode* inode;
    if ((ret = vfs_lookup_path((char*)path, &inode)) != 0) {
        #ifdef DEBUG
            perror(ret);
        #else
            printf("That file dosen't exists");
        #endif
        printf("\n");
        return;
    }
    if (inode->mode == VFS_DIR) {
        printf("That path is a directory");
        printf("\n");
        return;
    }

    /*
        If the file is too big, it cannot be printed
        That is a design issue
    */
    if (inode->size == 0) {
        printf("\n");
        return;
    }

    u8* bytes = kmalloc(inode->size + 1);
    if (!bytes) {
        printf("Not enough memory to read the file\n");
        return;
    }

    long read = (long)vfs_read(inode, bytes, inode->size, 0);
    if (read < 0) read = 0;
    bytes[read] = 0;

    printf("%s\n", bytes);
    kfree(bytes);
}

static void cmd_fsinfo(u8 color) {
    if (!fss[actual_fs]) {
        printc("\nFilesystem not mounted. Run 'fsmount' first.\n", VGA_COLOR_RED);
        return;
    }
    printc("\n", color);
    fat32_print_info(fss[actual_fs], color);
}

static void cmd_touch(u8 color) {
    u8 path[PATH_MAX];

    printc("\nPath: ", color);
    input(path, 32, color);
    
    vfs_create_path((char*)path);

    printf("\n");
}

static void cmd_rm(u8 color) {
    unsigned char fname[32];
    if (!fss[actual_fs]) { printf("Not mounted\n"); return; }

    printc("\nFilename to delete: ", color);
    input(fname, 32, color);
    printc("\n", color);

    printc("Are you sure? (y/n): ", VGA_COLOR_LIGHT_RED);
    unsigned char confirm[4];
    input(confirm, 4, color);
    printc("\n", color);
    if (confirm[0] != 'y' && confirm[0] != 'Y') {
        printc("Cancelled.\n", color);
        return;
    }

    int result = fat32_delete_file(fss[actual_fs], (char*)fname);
    if (result == 0) {
        printc("Deleted: ", color);
        printc((char*)fname, color);
        printc("\n", color);
    } else {
        printc("Failed to delete (file not found or FS error).\n", VGA_COLOR_RED);
    }
}

static void cmd_cp(u8 color) {
    u64 transferred;
    u32 size;
    u8 src[PATH_MAX], dst[PATH_MAX];
    u8 chunk[1024];
    struct vfs_inode* src_inode,* dst_inode;
    struct vfs_file* src_file,* dst_file;
    int trips;
    int ret;
    int i;

    printc("\nSource path: ", color);
    input(src, PATH_MAX, color);
    printc("\nDestination path: ", color);
    input(dst, PATH_MAX, color);
    printc("\n", color);

    if ((ret = vfs_lookup_path((char*)src, &src_inode)) != 0) {
        #ifdef DEBUG
            perror(ret);
        #else
            printf("That file dosen't exists\n");
        #endif
        return;
    }
    if (src_inode->mode == VFS_DIR) {
        printf("The source is a directory\n");
        return;
    }

    ret = vfs_lookup_path((char*)dst, &dst_inode);
    if (ret == -ENOENT) {
        // Create the file if it dosen't exists and look it up again (dst_inode isn't set yet)
        if ((ret = vfs_create_path((char*)dst)) != 0 ||
            (ret = vfs_lookup_path((char*)dst, &dst_inode)) != 0) {
            printf("Couldn't create the destination file\n");
            return;
        }
    } else if (ret != 0) {
        printf("Invalid destination path\n");
        return;
    }

    src_file = vfs_open(src_inode, P_FILE_R);
    dst_file = vfs_open(dst_inode, P_FILE_W);
    if (!src_file || !dst_file) {
        printf("Couldn't open the files\n");
        if (src_file) vfs_close(src_file);
        if (dst_file) vfs_close(dst_file);
        return;
    }

    transferred = 0;
    trips = (src_inode->size / 1024) + 1;

    for (i = 1; i <= trips; i++) {
        size = i == trips ? src_inode->size - transferred : 1024;
        transferred += size;

        vfs_read_file(src_file, chunk, size);
        vfs_write_file(dst_file, chunk, size);
    }

    vfs_close(src_file);
    vfs_close(dst_file);
}

static void cmd_mv(u8 color) {
    #if 0
    unsigned char src[32], dst[32];
    if (!fs[actual_fs]) { printf("Not mounted\n"); return; }

    printc("\nSource filename: ", color);
    input(src, 32, color);
    printc("\nDestination filename: ", color);
    input(dst, 32, color);
    printc("\n", color);

    struct fs_entries_t entries = fs[actual_fs]->root_dir.get_entries(&fs[actual_fs]->root_dir);
    int found = -1;
    for (int i = 0; i < (int)entries.count; i++) {
        if (entries.entries[i].type != ENTRY_FILE) continue;
        const char *a = entries.entries[i].file.name;
        const unsigned char *b = src;
        int match = 1;
        while (*a && *b) {
            char ca = (*a >= 'a' && *a <= 'z') ? *a - 32 : *a;
            char cb = (*b >= 'a' && *b <= 'z') ? *b - 32 : *b;
            if (ca != cb) { match = 0; break; }
            a++; b++;
        }
        if (match && *a == '\0' && *b == '\0') { found = i; break; }
    }

    if (found < 0) { printc("Source not found.\n", VGA_COLOR_RED); return; }

    static u8 mvbuf[4096];
    int total = 0, chunk, j = 0;
    while (total < 4096) {
        u8 tmp[128];
        chunk = entries.entries[found].file.read(
            (void*)&entries.entries[found].file, j * 128, 128, tmp);
        if (chunk <= 0) break;
        for (int k = 0; k < chunk && total < 4096; k++)
            mvbuf[total++] = tmp[k];
        j++;
    }

    int rc = fat32_create_file(fs[actual_fs], (char*)dst, mvbuf, total);
    if (rc != 0) { printc("Move failed (could not create dst).\n", VGA_COLOR_RED); return; }

    fat32_delete_file(fs[actual_fs], (char*)src);
    printc("Moved: ", color);
    printc((char*)src, color);
    printc(" -> ", color);
    printc((char*)dst, color);
    printc("\n", color);
    #endif
}

static void cmd_mkdir(u8 color) {
    u8 dname[PATH_MAX];
    if (!fss[actual_fs]) { printf("Not mounted\n"); return; }

    printc("\nDirectory path: ", color);
    input(dname, 200, color);
    printc("\n", color);

    int result = vfs_mkdir_path((char*)dname);
    
    if (result != 0) {
        printf("Failed to create directory\n");
        if (result == -ENODEV) printf("Partition may be in read only\n");
    }
}

static void cmd_echo(u8 color) {
    unsigned char msg[256];
    printc("\n", color);
    input(msg, 256, color);
    printc("\n", color);
    printc((char*)msg, color);
    printc("\n", color);
}

static void cmd_write(u8 color) {
    unsigned char fname[PATH_MAX];
    unsigned char content[256];
    struct vfs_inode* inode;
    if (!fss[actual_fs]) { printf("Not mounted\n"); return; }

    printc("\nFile path: ", color);
    input(fname, PATH_MAX, color);
    printc("\nText to append: ", color);
    input(content, 255, color);
    printc("\n", color);

    // It used to always report success without writing anything
    long result = -1;
    size_t len = strlen((char*)content);
    if (vfs_lookup_path((char*)fname, &inode) == 0 && inode->mode != VFS_DIR)
        result = (long)vfs_write(inode, content, len, inode->size);

    if (result == (long)len) {
        printc("Appended to: ", color);
        printc((char*)fname, color);
        printc("\n", color);
    } else {
        printc("Failed (file not found or FS error).\n", VGA_COLOR_RED);
    }
}

static void cmd_uptime(u8 color) {
    u32 ticks = pit_timer;
    u32 seconds = ticks / PITHZ;
    u32 minutes = seconds / 60;
    u32 hours   = minutes / 60;
    seconds %= 60;
    minutes %= 60;

    printf("\nUptime: %dh %dm %ds (%d ticks)\n", hours, minutes, seconds, ticks);
}

static void cmd_meminfo(u8 color) {
    const u64 end    = (u64)get_kalloc_end();
    const u64 length = get_heap_length();
    const u64 window = end > (u64)get_heap_addr() ? end - (u64)get_heap_addr() : 0;

    printc("\nMemory:\n", color);
    printf("  Region base : %llx\n", (u64)get_heap_addr());
    printf("  Heap end    : %llx (%lluMb window)\n", end, window / 1048576);
    printf("  Memory size : %lluMb\n", length / 1048576);
    printc("\n", color);
}

static GkState gk_state;

static void cmd_gk(u8 color) {
    printc("\nGeckoOS scripting language is running!\n", color);
}

static void cmd_gk_run_file(const char* filename, u8 color) {
    #if 0
    if (!fs[actual_fs]) {
        printc("\nFilesystem not mounted. Run 'fsmount' first.\n", VGA_COLOR_RED);
        return;
    }

    struct fs_entries_t entries = fs[actual_fs]->root_dir.get_entries(&fs[actual_fs]->root_dir);

    int found = -1;
    for (int i = 0; i < (int)entries.count; i++) {
        if (entries.entries[i].type != ENTRY_FILE) continue;
        const char *a = entries.entries[i].file.name;
        const char *b = filename;
        int match = 1;
        while (*a && *b) {
            char ca = (*a >= 'a' && *a <= 'z') ? *a - 32 : *a;
            char cb = (*b >= 'a' && *b <= 'z') ? *b - 32 : *b;
            if (ca != cb) { match = 0; break; }
            a++; b++;
        }
        if (match && *a == '\0' && *b == '\0') { found = i; break; }
    }

    if (found < 0) {
        printc("\nFile not found: ", VGA_COLOR_RED);
        printc((char*)filename, VGA_COLOR_RED);
        printc("\n", color);
        return;
    }

    static char src_buf[GK_MAX_SRC];
    int total = 0, chunk, offset = 0;
    while (total < GK_MAX_SRC - 1) {
        u8 tmp[128];
        chunk = entries.entries[found].file.read(
            (void*)&entries.entries[found].file, offset, 128, tmp);
        if (chunk <= 0) break;
        for (int k = 0; k < chunk && total < GK_MAX_SRC - 1; k++)
            src_buf[total++] = (char)tmp[k];
        offset += chunk;
    }
    src_buf[total] = '\0';

    printc("\n", color);
    gk_init(&gk_state);
    gk_run(&gk_state, src_buf);
    #endif
}

static void cmd_lspci(u8 color) {
    printf("\n");
    (void)color;
    pci_lspci();
}

static u32 parse_ip(const char *str) {
    u32 a = 0, b = 0, c = 0, d = 0;
    int i = 0;
    while (*str >= '0' && *str <= '9') { a = a * 10 + (*str - '0'); str++; }
    if (*str == '.') { str++; i++; }
    while (*str >= '0' && *str <= '9') { b = b * 10 + (*str - '0'); str++; }
    if (*str == '.') { str++; i++; }
    while (*str >= '0' && *str <= '9') { c = c * 10 + (*str - '0'); str++; }
    if (*str == '.') { str++; i++; }
    while (*str >= '0' && *str <= '9') { d = d * 10 + (*str - '0'); str++; }
    return IP(a, b, c, d);
}

static void print_ip(u32 ip)
    { printf("%d.%d.%d.%d", (ip >> 24) & 0xFF,(ip >> 16) & 0xFF, (ip >> 8) & 0xFF, (ip) & 0xFF); }

static void process_rx_packets(void) {
    u8 buf[2048];
    u16 len;

    while (e1000_receive(buf, &len) == 0)
        net_handle_packet(buf, len);
}

static void cmd_ping(u8 color) {
    (void)color;

    printc("\nUsage: ping <ip> (e.g. ping 10.0.2.2)\n", VGA_COLOR_LIGHT_GREY);
    printc("Our IP: ", VGA_COLOR_LIGHT_CYAN);
    print_ip(net_ip);
    printc("\n", VGA_COLOR_LIGHT_GREY);

    unsigned char ip_str[32];
    printc("\nEnter IP to ping: ", color);
    input(ip_str, 32, color);
    printc("\n", color);

    if (strlen((char *)ip_str) == 0) {
        printc("No IP specified.\n", VGA_COLOR_RED);
        return;
    }

    u32 target_ip = parse_ip((char *)ip_str);
    printc("Pinging ", color);
    print_ip(target_ip);
    printc(" ...\n", color);

    arp_request(target_ip);

    u64 tick_start = lapic_timer_tick;
    int resolved = 0;
    u8 mac[6];

    while (lapic_timer_tick - tick_start < 100) {
        process_rx_packets();
        if (arp_resolve(target_ip, mac)) {
            resolved = 1;
            break;
        }
    }

    if (!resolved) {
        printc("ARP timeout - could not resolve MAC address\n", VGA_COLOR_RED);
        return;
    }

    printc("ARP resolved, sending echo requests...\n", VGA_COLOR_LIGHT_GREEN);

    int sent = 0;
    int received = 0;
    u16 ping_id = 0x1234;

    for (int i = 0; i < 4; i++) {
        icmp_clear_reply();
        icmp_send_echo_request(target_ip, ping_id, i);
        sent++;

        u64 wait_start = lapic_timer_tick;
        int got_reply = 0;

        while (lapic_timer_tick - wait_start < 100) {
            process_rx_packets();
            if (icmp_got_reply()) {
                got_reply = 1;
                break;
            }
        }

        if (got_reply) {
            received++;
            printc("Reply from ", VGA_COLOR_LIGHT_GREEN);
            print_ip(target_ip);
            printc("\n", color);
        } else
            printc("Request timed out\n", VGA_COLOR_RED);

        // timer_wait(50);
    }

    printc("\n--- Ping Statistics ---\n", VGA_COLOR_LIGHT_CYAN);
    printf("Sent: %d, Received: %d, Lost: %d\n", sent, received, sent - received);
}

static void cmd_runelf(u8 color) {
    unsigned char filename[32];

    printf("\nEnter the filename: ");
    input(filename, 32, color);

    #if 0
    Buffer_t file = readfile(filename);
    printf("\n");
    if (!file.bytes) {
        printf("That file dosen't exists!\n");
        return;
    }
    elf_load_file(file.bytes);

    kfree(file.bytes);
    #endif
}

static void cmd_processes(u8 color) {
    printf("\nProcesses count: %d\n", nr_processes);
}

static void cmd_show_usb(u8 color) {
    printf("\n");
    for (int i = 0; i < usb_devices_count; i++) {}
        // printf("%s USB (%02X:%02X.%x)\n", USBTypesTable[usb_devices[i].type], usb_devices[i].data.controller->bus, usb_devices[i].data.controller->slot, usb_devices[i].data.controller->func);
}

static void cmd_show_usb_info(u8 color) {
    // Shows info about every connected USB that is supported

    printf("\n");
    for (int i = 0; i < usb_devices_count; i++) {
        bool connected = usb_devices[i].is_connected(&usb_devices[i]);
        printf("%s USB %s\n", usb_types_table[usb_devices[i].type], connected ? "" : " (Disconnected)");
        if (!connected) continue;

        // Zeroed so descriptors that aren't fetched have bLength 0 instead of garbage
        struct usb_string_descriptor string;
        memset(&string, 0, sizeof(string));
        usb_get_string(&usb_devices[i], &string, 0, 0);

        int langs = string.header.bLength >= 2 ? (string.header.bLength - 2) / 2 : 0;
        u16 default_code = 0x0409;
        bool found = false;
        for (int y = 0; y < langs; y++)
            if (string.string[y] == default_code) found = true;
        if (!found && langs) default_code = string.string[0]; // [langs] was one past the end

        struct usb_string_descriptor manufacter;
        struct usb_string_descriptor product;
        struct usb_configuration_descriptor config;
        struct usb_string_descriptor config_string;
        memset(&manufacter, 0, sizeof(manufacter));
        memset(&product, 0, sizeof(product));
        memset(&config, 0, sizeof(config));
        memset(&config_string, 0, sizeof(config_string));

        if (usb_devices[i].data.device_descriptor.iProduct) usb_get_string(&usb_devices[i], &product, usb_devices[i].data.device_descriptor.iProduct, default_code);
        if (usb_devices[i].data.device_descriptor.iManufacter) usb_get_string(&usb_devices[i], &manufacter, usb_devices[i].data.device_descriptor.iManufacter, default_code);

        usb_devices[i].set_control_tranfer(&usb_devices[i], usb_devices[i].data.pipes[0], (struct usb_setup_packet){
            .requesttype = 0x80,
            .request = REQUEST_GET_DESCRIPTOR,
            .value = DESCRIPTOR_TYPE_CONFIGURATION << 8,
            .index = 0,
            .lenght = sizeof(config)
        }, &config, false);
        if (config.iConfiguration) usb_get_string(&usb_devices[i], &config_string, config.iConfiguration, default_code);

        printf("\n");
        printf("USB Descriptor parsed:\n");
        if (product.header.bLength > 2) {
            printf("  USB Product: ");
            for (int y = 0; y < (product.header.bLength - 2) / 2; y++)
                printf("%c", product.string[y]);
            printf("\n");
        }
        if (manufacter.header.bLength > 2) {
            printf("  USB Manufacter: ");
            for (int y = 0; y < (manufacter.header.bLength - 2) / 2; y++)
                printf("%c", manufacter.string[y]);
            printf("\n");
        }
        printf("  USB Class code: 0x%x\n", usb_devices[i].data.device_descriptor.bDeviceclass);
        printf("  USB SubClass code: 0x%x\n", usb_devices[i].data.device_descriptor.bSubdeviceclass);
        printf("  USB Device Protocol: 0x%x\n", usb_devices[i].data.device_descriptor.bDeviceprotocol);
        printf("  USB VendorID: %d\n", usb_devices[i].data.device_descriptor.idVendor);
        printf("  USB ProductID: %d\n", usb_devices[i].data.device_descriptor.idProduct);
        printf("  USB Possible configurations: %d\n", usb_devices[i].data.device_descriptor.bNumConfigurations);
        printf("  USB Max packet size: %d\n", usb_devices[i].data.device_descriptor.bMaxpacketsize);
        printf("  USB Supported langs: %d\n", langs);
        for (int y = 0; y < langs; y++)
            printf("    USB Supported lang: 0x%04x\n", ((u16*)string.string)[y]);
        printf("USB Configuration #0:\n");
        printf("  USB Configuration name: ");
        for (int y = 0; y < (config_string.header.bLength - 2) / 2; y++)
            printf("%c", config_string.string[y]);
        printf("\n");
        printf("  USB Configuration interfaces num: %d\n", config.bNumInterfaces);
        printf("  USB Configuration max power: %dmA\n", config.bMaxPower / 2);

        hid_kbd_init(&usb_devices[i]); // TODO: Add compatibility to other type of devices
    }
}

static void cmd_showdrives(u8 color) {
    printf("\n");
    for (int i = 0; i < 32; i++) { // Note: Hardcode size
        if (!get_kdrive(i)) continue;
        printf("%p: %s - %s\n", get_kdrive(i), get_kdrive(i)->sysname, get_kdrive(i)->name);
    }

    if (fss[actual_fs])
        printf("Actual filesystem's drive: %s\n", fss[actual_fs]->drive->name);
}

static void cmd_mounts(u8 color) {
    printf("\n");
    for (int i = 0; i < 24; i++) {
        // if (!mounts[i]) continue;
        // printf("%s mounted on %s\n", mounts[i]->fs->volume_name, mounts[i]->mountpoint->name);
    }
}

static void cmd_cd(u8 color) {
    printf("\n");
    u8 path[PATH_MAX];

    printf("Actual path: %s\n", actual_path.path);
    printf("Enter the path (must be from the root directory): ");
    input(path, 4096, color);

    struct vfs_inode* inode;
    if (vfs_lookup_path((char*)path, &inode) != 0) { // Other errors left inode uninitialized
        printf("\nPath not found\n");
        return;
    }
    if (inode->mode != VFS_DIR) {
        printf("\nThat path isn't a directory\n");
        return;
    }

    strcpy(actual_path.path, (char*)path);
    actual_path.inode = inode;
    printf("\n");
}

static int streq(unsigned char *a, char *b) {
    while (*a && *b) {
        if (*a != *b) return 0;
        a++; b++;
    }
    return *a == (unsigned char)*b;
}

static const char* starts_with(const unsigned char* str, const char* prefix) {
    while (*prefix) {
        if (*str != (unsigned char)*prefix) return 0;
        str++; prefix++;
    }
    return (const char*)str;
}

void run_command(unsigned char *cmd_input, u8 color) {
    const char* after_gk = starts_with(cmd_input, "gk ");
    if (after_gk) {
        while (*after_gk == ' ') after_gk++;
        if (*after_gk != '\0') {
            cmd_gk_run_file(after_gk, color);
            return;
        }
    }

    for (int i = 0; i < num_commands; i++) {
        if (streq(cmd_input, commands[i].name)) {
            commands[i].func(color);
            return;
        }
    }

    if (strlen((char*)cmd_input) != 0)
        printc("\nUnknown command. Type 'help' for available commands\n", color);
    else
        printc("\n", color);
}
