#include <drivers/clock/lapic.h>
#include <drivers/drives.h>
#include <drivers/hid/keyboard.h>
#include <drivers/hid/keyboard_scancode.h>
#include <drivers/input.h>
#include <drivers/clock/pit.h>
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
#include <terminal/printf.h>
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
#include <net/udp.h>
#include <net/dns.h>
#include <drivers/e1000.h>
#include <boot/multiboot2.h>

extern u32 memsize_grub;

static const char* starts_with(const unsigned char* str, const char* prefix);

// Copies the Nth space separated argument of args into dest
static void get_arg(const char* args, int arg_num, char* dest, int max_len) {
    if (!args) { dest[0] = '\0'; return; }
    int current_arg = 0;
    const char* p = args;
    while (*p) {
        while (*p == ' ') p++; // skip leading spaces
        if (*p == '\0') break;

        if (current_arg == arg_num) {
            int len = 0;
            while (*p != ' ' && *p != '\0' && len < max_len - 1) {
                dest[len++] = *p++;
            }
            dest[len] = '\0';
            return;
        }

        while (*p != ' ' && *p != '\0') p++;
        current_arg++;
    }
    dest[0] = '\0';
}

// Returns the rest of the line starting at the Nth argument (spaces included), or "" if there isn't one
static const char* get_rest(const char* args, int arg_num) {
    if (!args) return "";
    const char* p = args;
    for (int current_arg = 0; ; current_arg++) {
        while (*p == ' ') p++;
        if (*p == '\0' || current_arg == arg_num) return p;
        while (*p != ' ' && *p != '\0') p++;
    }
}

// Command table
static Command commands[] = {
    // --- system / info ---
    { "help",          cmd_help          },
    { "hello",         cmd_hello         },
    { "contributors",  cmd_contributors  },
    { "clear",         cmd_clear         },
    { "version",       cmd_version       },
    { "chars",         cmd_chars         },
    { "uptime",        cmd_uptime        },
    { "meminfo",       cmd_meminfo       },
    { "lspci",         cmd_lspci         },
    { "showdrives",    cmd_showdrives    },
    { "mounts",        cmd_mounts        },
    // --- keyboard ---
    { "setkeyswe",     cmd_setkeyswe     },
    { "setkeyus",      cmd_setkeyus      },
    { "setkeyuk",      cmd_setkeyuk      },
    // --- timer / power ---
    { "sleep",         cmd_sleep5        },
    { "reboot",        cmd_reboot        },
    { "ticks",         cmd_print_ticks   },
    // --- scripting ---
    { "gk",            cmd_gk            },
    // --- filesystem ---
    { "fsmount",       cmd_fsmount       },
    { "ls",            cmd_ls            },
    { "cat",           cmd_cat           },
    { "fsinfo",        cmd_fsinfo        },
    { "touch",         cmd_touch         },
    { "rm",            cmd_rm            },
    { "cp",            cmd_cp            },
    { "mv",            cmd_mv            },
    { "mkdir",         cmd_mkdir         },
    { "echo",          cmd_echo          },
    { "write",         cmd_write         },
    { "runelf",        cmd_runelf        },
    { "cd",            cmd_cd            },
    { "remountdrive",  cmd_remountdrive  },
    // --- network ---
    { "ping",          cmd_ping          },
    { "udpsend",       cmd_udpsend       },
    { "dns",           cmd_dns           },
    { "listhostfiles", cmd_listhostfiles },
    { "hostfilesize",  cmd_hostfilesize  },
    { "pullhostfile",  cmd_pullhostfile  },
    // --- proccess ---
    { "processes",     cmd_processes     },
    // --- external devices (usb) ----
    { "lsusb",         cmd_show_usb      },
    { "showusbs",      cmd_show_usb_info },
};

static int num_commands = sizeof(commands) / sizeof(commands[0]);

static const char* help_lines[] = {
    "--- System ---",
    "help         - Show this message",
    "hello        - Say hello",
    "contributors - List contributors",
    "clear        - Clear the screen",
    "version      - OS version",
    "chars        - Print available characters",
    "uptime       - Show system uptime (ticks)",
    "meminfo      - Show memory info",
    "lspci        - List PCI devices",
    "processes    - Show the count of active processes",
    "",
    "--- Keyboard ---",
    "setkeyswe - Swedish QWERTY layout",
    "setkeyus  - US QWERTY layout",
    "setkeyuk  - UK QWERTY layout",
    "",
    "--- Timer / Power ---",
    "sleep  - Sleep 5 seconds",
    "ticks  - Print timer tick count",
    "reboot - Reboot",
    "",
    "--- Scripting ---",
    "gk        - GK scripting language (demo)",
    "gk <file> - Run a .gk script from the FS",
    "",
    "--- FAT32 Filesystem ---",
    "fsmount                 - Mount the FAT32 data disk (fat32.img)",
    "ls                      - List files in root directory",
    "cat <path>              - Read and display a file",
    "fsinfo                  - Show volume info (label, size, clusters)",
    "touch <path> [content]  - Create a new file, optionally with content",
    "rm <file>               - Delete a file",
    "cp <src> <dst>          - Copy a file to a new path",
    "mv <src> <dst>          - Move/rename a file",
    "mkdir <path>            - Create a new directory",
    "echo <text>             - Print text to screen",
    "write <path> <text>     - Append text to an existing file",
    "runelf <path>           - Runs an ELF file",
    "showdrives              - Show the connected drives",
    "mounts                  - Show the mount points",
    "cd <path>               - Change directory (or show the current one)",
    "remountdrive <drive>    - Tries to remount a drive (To see the status code)",
    "",
    "--- Network ---",
    "ping <ip>                   - Ping an IP address (e.g. ping 10.0.2.2)",
    "udpsend <ip[:port]> <text>  - Sends a UDP message to a specified IP",
    "dns <hostname>              - Uses the DNS 8.8.4.4 to get the IP of a host",
    "listhostfiles               - List files available on the host",
    "hostfilesize <name>         - Show the size of a file on the host",
    "pullhostfile <name> [local] - Download a file from the host (10.0.2.2:8080)",
    "",
    "--- USB ---",
    "lsusb    - Show connected supported devices (UHCI Controllers)",
    "showusbs - Show connected supported devices info (USB Descriptor)",
    0
};

#define SPACE_SC 0x39

// This file will be useless if someone implements elfs, but at least this file if very good to debug
struct dentry actual_path;

static void cmd_help(char *args, u8 color) {
    (void)args;
    int num_lines = 0;
    while (help_lines[num_lines] != 0) num_lines++;

    int rows = terminal_rows() - 2;   /* leave room for the footer */
    if (rows > 40) rows = 40;
    if (rows < 1)  rows = 20;

    // Split the help into sheets (sections separated by blank lines) and pack
    // as many whole sheets as fit into each page
    int sheet_start[16];
    int sheet_len[16];
    int n_sheets = 0;
    int cur = 0;
    for (int i = 0; i < num_lines && n_sheets < 16; i++) {
        if (help_lines[i][0] == '\0') {
            if (i > cur) {
                sheet_start[n_sheets] = cur;
                sheet_len[n_sheets] = i - cur;
                n_sheets++;
            }
            cur = i + 1;
        }
    }
    if (cur < num_lines && n_sheets < 16) {
        sheet_start[n_sheets] = cur;
        sheet_len[n_sheets] = num_lines - cur;
        n_sheets++;
    }

    int page_start[16];
    int page_end[16];
    int pages = 0;
    int lines = 0;
    int first = -1;
    for (int s = 0; s < n_sheets; s++) {
        if (first < 0) { first = s; lines = 0; }
        if (first != s && lines + sheet_len[s] > rows) {
            page_start[pages] = sheet_start[first];
            page_end[pages]   = sheet_start[s];
            pages++;
            first = s;
            lines = 0;
        }
        lines += sheet_len[s];
    }
    if (first >= 0) {
        page_start[pages] = sheet_start[first];
        page_end[pages]   = num_lines;
        pages++;
    }

    int page = 0;

    while (1) {
        terminal_clear(color);
        for (int k = page_start[page]; k < page_end[page]; k++) {
            if (help_lines[k][0] == '\0') {
                printc("\n", color);
                continue;
            }
            if (help_lines[k][0] == '-') {
                printc((char*)help_lines[k], VGA_COLOR_LIGHT_CYAN);
            } else {
                printc((char*)help_lines[k], color);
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

static void cmd_hello(char *args, u8 color) {
    (void)args;
    printc("Hello, world!\n", color);
}

static void cmd_contributors(char *args, u8 color) {
    (void)args;
    printc("--- Contributors ---\n", color);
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
    printc("slothscript\n", color);
}

static void cmd_setkeyswe(char *args, u8 color) {
    (void)args;
    set_layout(PS2_LAYOUTS[1]);
    printc("Keyboard layout set to Swedish QWERTY\n", color);
}

static void cmd_setkeyus(char *args, u8 color) {
    (void)args;
    set_layout(PS2_LAYOUTS[0]);
    printc("Keyboard layout set to US QWERTY\n", color);
}

static void cmd_setkeyuk(char *args, u8 color) {
    (void)args;
    set_layout(PS2_LAYOUTS[2]);
    printc("Keyboard layout set to UK QWERTY\n", color);
}

static void cmd_clear(char *args, u8 color) {
    (void)args;
    terminal_clear(color);
}

static void cmd_version(char *args, u8 color) {
    (void)args;
    printc("GeckoOS v2.0 (GRUB/Multiboot2)\n", color);
}

static void cmd_chars(char *args, u8 color) {
    (void)args;
    printc("\n  ", color);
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

static void cmd_sleep5(char *args, u8 color) {
    (void)args;
    printf("Sleeping for 5 seconds...\n");
    pit_timer_wait_ms(PITHZ * 5);
    printf("Done!\n");
}

static void cmd_reboot(char *args, u8 color) {
    (void)args;
    printf("Rebooting...");
    printf("There isn't a function to reboot yet\n");
    printf("Please imagine that we rebooted it\n");
}

static void cmd_print_ticks(char *args, u8 color) {
    (void)args;
    printf("Lapic tick: %llu\n", lapic_timer_tick);
    printf("PIT tick: %llu\n", pit_timer);
}

static void cmd_fsmount(char *args, u8 color) {
    (void)args;
    printf("they are already mounted\n");
}

static void cmd_ls(char *_, u8 color) {
    int i;
    struct filesystem_entries entries;

    struct vfs_filesystem* vfs;
    if (!(vfs = vfs_get_root())) { printf("Not mounted\n"); return; }
    entries = vfs->fs_father->root_dir.get_entries(&vfs->fs_father->root_dir);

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

static void cmd_cat(char *args, u8 color) {
    char path[PATH_MAX];

    get_arg(args, 0, path, PATH_MAX);
    if (path[0] == '\0') {
        printc("Usage: cat <path>\n", VGA_COLOR_RED);
        return;
    }

    int ret;

    struct vfs_inode* inode;
    if ((ret = vfs_lookup_path(path, &inode)) != 0) {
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

static void cmd_fsinfo(char *_, u8 color) {
    struct vfs_filesystem* vfs;
    if (!(vfs = vfs_get_root())) { printf("Not mounted\n"); return; }

    if (vfs->fs_father->fs_type == FS_TYPE_FAT32)
        fat32_print_info(vfs->fs_father, color);
}

static void cmd_touch(char *args, u8 color) {
    char path[PATH_MAX];

    get_arg(args, 0, path, PATH_MAX);
    const char* content = get_rest(args, 1);

    if (path[0] == '\0') {
        printc("Usage: touch <path> [content]\n", VGA_COLOR_RED);
        return;
    }

    int ret = vfs_create_path(path);
    if (ret != 0) {
        printc("Failed to create file\n", VGA_COLOR_RED);
        if (ret == -ENODEV) printf("Partition may be in read only\n");
        return;
    }

    size_t len = strlen(content);
    if (len == 0) return;

    struct vfs_inode* inode;
    if (vfs_lookup_path(path, &inode) != 0 ||
        vfs_write(inode, (const u8*)content, len, 0) != len) {
        printc("File created, but writing its content failed\n", VGA_COLOR_RED);
    }
}

static void cmd_rm(char *args, u8 color) {
    char fname[32];

    struct vfs_filesystem* vfs;
    if (!(vfs = vfs_get_root())) { printf("Not mounted\n"); return; }

    get_arg(args, 0, fname, 32);
    if (fname[0] == '\0') {
        printc("Usage: rm <filename>\n", VGA_COLOR_RED);
        return;
    }

    printc("Delete ", color);
    printc(fname, color);
    printc("? (y/n): ", VGA_COLOR_LIGHT_RED);
    unsigned char confirm[4];
    input(confirm, 4, color);
    if (confirm[0] != 'y' && confirm[0] != 'Y') {
        printc("Cancelled.\n", color);
        return;
    }

    // TEMPORAL
    int result = fat32_delete_file(vfs->fs_father, (char*)fname);
    if (result == 0) {
        printc("Deleted: ", color);
        printc(fname, color);
        printc("\n", color);
    } else {
        printc("Failed to delete (file not found or FS error).\n", VGA_COLOR_RED);
    }
}

static void cmd_cp(char *args, u8 color) {
    u64 transferred;
    u32 size;
    char src[PATH_MAX], dst[PATH_MAX];
    u8 chunk[1024];
    struct vfs_inode* src_inode,* dst_inode;
    struct vfs_file* src_file,* dst_file;
    int trips;
    int ret;
    int i;

    get_arg(args, 0, src, PATH_MAX);
    get_arg(args, 1, dst, PATH_MAX);
    if (src[0] == '\0' || dst[0] == '\0') {
        printc("Usage: cp <src> <dst>\n", VGA_COLOR_RED);
        return;
    }

    if ((ret = vfs_lookup_path(src, &src_inode)) != 0) {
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

    ret = vfs_lookup_path(dst, &dst_inode);
    if (ret == -ENOENT) {
        // Create the file if it dosen't exists and look it up again (dst_inode isn't set yet)
        if ((ret = vfs_create_path(dst)) != 0 ||
            (ret = vfs_lookup_path(dst, &dst_inode)) != 0) {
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

static void cmd_mv(char *_, u8 color) {
    // TODO: port to the VFS (the old FAT32-only version used a removed API)
    printc("mv isn't supported on the VFS yet\n", VGA_COLOR_RED);
}

static void cmd_mkdir(char *args, u8 color) {
    char dname[PATH_MAX];
    if (!vfs_get_root()) { printf("Not mounted\n"); return; }

    get_arg(args, 0, dname, PATH_MAX);
    if (dname[0] == '\0') {
        printc("Usage: mkdir <path>\n", VGA_COLOR_RED);
        return;
    }

    int result = vfs_mkdir_path(dname);

    if (result != 0) {
        printf("Failed to create directory\n");
        if (result == -ENODEV) printf("Partition may be in read only\n");
    }
}

static void cmd_echo(char *args, u8 color) {
    printc(args, color);
    printc("\n", color);
}

static void cmd_write(char *args, u8 color) {
    char fname[PATH_MAX];
    struct vfs_inode* inode;
    if (!vfs_get_root()) { printf("Not mounted\n"); return; }

    get_arg(args, 0, fname, PATH_MAX);
    const char* content = get_rest(args, 1);
    if (fname[0] == '\0') {
        printc("Usage: write <path> <text>\n", VGA_COLOR_RED);
        return;
    }

    // It used to always report success without writing anything
    long result = -1;
    size_t len = strlen(content);
    if (vfs_lookup_path(fname, &inode) == 0 && inode->mode != VFS_DIR)
        result = (long)vfs_write(inode, (const u8*)content, len, inode->size);

    if (result == (long)len) {
        printc("Appended to: ", color);
        printc(fname, color);
        printc("\n", color);
    } else {
        printc("Failed (file not found or FS error).\n", VGA_COLOR_RED);
    }
}

static void cmd_uptime(char *args, u8 color) {
    (void)args;
    u32 ticks = pit_timer;
    u32 seconds = ticks / PITHZ;
    u32 minutes = seconds / 60;
    u32 hours   = minutes / 60;
    seconds %= 60;
    minutes %= 60;

    printf("Uptime: %dh %dm %ds (%d ticks)\n", hours, minutes, seconds, ticks);
}

static void cmd_meminfo(char *_, u8 color) {
    const u64 end    = (u64)get_kalloc_end();
    const u64 length = get_heap_length();
    const u64 window = end > (u64)get_heap_addr() ? end - (u64)get_heap_addr() : 0;

    printc("Memory:\n", color);
    printf("  Region base : %llx\n", (u64)get_heap_addr());
    printf("  Heap end    : %llx (%lluMb window)\n", end, window / 1048576);
    printf("  Memory size : %lluMb\n", length / 1048576);
}

static GkState gk_state;

static void cmd_gk(char *args, u8 color) {
    if (args && *args != '\0') {
        cmd_gk_run_file(args, color);
        return;
    }
    printc("GeckoOS scripting language is running!\n", color);
}

static void cmd_gk_run_file(const char* filename, u8 color) {
    #if 0
    if (!fs[actual_fs]) {
        printc("Filesystem not mounted. Run 'fsmount' first.\n", VGA_COLOR_RED);
        return;
    }

    struct filesystem_entries entries = fs[actual_fs]->root_dir.get_entries(&fs[actual_fs]->root_dir);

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
        printc("File not found: ", VGA_COLOR_RED);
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

    gk_init(&gk_state);
    gk_run(&gk_state, src_buf);
    #endif
}

static void cmd_lspci(char *args, u8 color) {
    (void)args;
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

static void cmd_ping(char *args, u8 color) {
    char ip_str[32];
    get_arg(args, 0, ip_str, 32);

    if (ip_str[0] == '\0') {
        printc("Usage: ping <ip> (e.g. ping 10.0.2.2)\n", VGA_COLOR_LIGHT_GREY);
        printc("Our IP: ", VGA_COLOR_LIGHT_CYAN);
        print_ip(net_ip);
        printc("\n", VGA_COLOR_LIGHT_GREY);
        return;
    }

    u32 target_ip = parse_ip(ip_str);
    printc("Pinging ", color);
    print_ip(target_ip);
    printc(" ...\n", color);

    // Off-subnet hosts are resolved through the default gateway at layer 2
    u32 next_hop = ((target_ip & net_subnet) == (net_ip & net_subnet)) ? target_ip : net_gateway;

    arp_request(next_hop);

    u64 tick_start = lapic_timer_tick;
    int resolved = 0;
    u8 mac[6];

    while (lapic_timer_tick - tick_start < 100) {
        process_rx_packets();
        if (arp_resolve(next_hop, mac)) {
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

#define UDP_REPLY_TIMEOUT_MS 2000

// Pumps inbound packets until a reply to the outstanding UDP request arrives or the timeout elapses
static int udp_wait_reply(udp_reply_t *reply) {
    u64 start = pit_timer;
    while (pit_timer - start < (u64)UDP_REPLY_TIMEOUT_MS * PITHZ / 1000) {
        process_rx_packets();
        if (udp_request_try_reply(reply) == 0)
            return 1;
    }
    return 0;
}

static void cmd_udpsend(char *args, u8 color) {
    // args: <IP[:port]> <payload>
    char ip_str[64];

    get_arg(args, 0, ip_str, sizeof(ip_str));
    const char* payload = get_rest(args, 1);

    if (ip_str[0] == '\0' || payload[0] == '\0') {
        printc("Usage: udpsend <ip[:port]> <payload>\n", VGA_COLOR_LIGHT_GREY);
        return;
    }

    // Support ip:port as first arg
    u16 dst_port = 53; // default destination port
    char *colon = strchr(ip_str, ':');
    if (colon) {
        *colon = '\0';
        int p = 0;
        for (char *q = colon + 1; *q >= '0' && *q <= '9'; q++)
            p = p * 10 + (*q - '0');
        if (p > 0 && p <= 65535) dst_port = (u16)p;
    }

    u32 target_ip = parse_ip(ip_str);
    u16 src_port = 49152; // ephemeral source port

    printc("Sending UDP to ", color);
    print_ip(target_ip);
    printf(":%d\n", dst_port);

    // Send the datagram and start listening for a reply. We pump inbound
    // packets and poll for the reply ourselves.
    if (udp_request_start(target_ip, src_port, dst_port, payload, strlen(payload)) != 0) {
        printc("Failed to send UDP\n", VGA_COLOR_RED);
        return;
    }

    udp_reply_t reply;
    int got_reply = udp_wait_reply(&reply);
    udp_request_finish();

    if (got_reply) {
        printc("Reply from ", VGA_COLOR_LIGHT_GREEN);
        print_ip(reply.src_ip);
        printf(":%d (%d bytes): ", reply.src_port, reply.payload_len);
        for (u16 k = 0; k < reply.payload_len; k++)
            putchar((char)reply.payload[k], color);
        printc("\n", color);
    } else {
        printc("No reply received (timeout)\n", VGA_COLOR_LIGHT_GREY);
    }
}

// DNS lookup via 8.8.4.4. Sends a UDP query to port 53 and waits for a
// reply on an ephemeral port, then prints the first A record answer.
static void cmd_dns(char *args, u8 color) {
    char name[256];
    get_arg(args, 0, name, sizeof(name));

    if (name[0] == '\0') {
        printf("Usage: dns <hostname>\n");
        return;
    }

    send_dns(name);

    udp_reply_t reply;
    int got_reply = udp_wait_reply(&reply);
    udp_request_finish();

    if (!got_reply) {
        printc("No reply received (timeout)\n", VGA_COLOR_LIGHT_GREY);
        return;
    }

    u32 ip;
    if (dns_parse_reply(reply.payload, reply.payload_len, &ip) == 0) {
        printc(name, color);
        printc(" = ", VGA_COLOR_LIGHT_GREY);
        print_ip(ip);
        printc("\n", color);
        return;
    }

    int rcode = dns_reply_rcode(reply.payload, reply.payload_len);
    if (rcode > 0) {
        const char *why = "error";
        switch (rcode) {
        case 1: why = "FORMERR (malformed query)";  break;
        case 2: why = "SERVFAIL (server failed)";   break;
        case 3: why = "NXDOMAIN (no such domain)";  break;
        case 4: why = "NOTIMP (not implemented)";   break;
        case 5: why = "REFUSED";                    break;
        }
        printc(name, color);
        printc(": ", VGA_COLOR_LIGHT_GREY);
        printc((char*)why, VGA_COLOR_RED);
        printc("\n", color);
        return;
    }

    printc("Reply from ", VGA_COLOR_LIGHT_GREEN);
    print_ip(reply.src_ip);
    printf(":%d (%d bytes):\n", reply.src_port, reply.payload_len);
    for (u16 k = 0; k < reply.payload_len; k++)
        printf("%02x%c", reply.payload[k], (k % 16 == 15) ? '\n' : ' ');
    printc("\n", color);
}

// Host file transfer (see server/app.py)
#define PULL_HOST IP(10, 0, 2, 2)
#define PULL_PORT 8080
#define PULL_SRC_PORT 49152
#define PULL_STAGE_SIZE 16384

static u8 pull_stage[PULL_STAGE_SIZE];

static u32 pull_parse_dec(const char **p) {
    u32 v = 0;
    const char *s = *p;
    while (*s >= '0' && *s <= '9') { v = v * 10 + (*s - '0'); s++; }
    *p = s;
    return v;
}

static int pull_req_wait(const char *req, udp_reply_t *reply) {
    int ok = 0;
    if (udp_request_start(PULL_HOST, PULL_SRC_PORT, PULL_PORT, req, (u16)strlen(req)) == 0)
        ok = udp_wait_reply(reply);
    udp_request_finish();
    return ok;
}

static void cmd_listhostfiles(char *args, u8 color) {
    (void)args;

    udp_reply_t reply;
    if (!pull_req_wait("LIST", &reply)) {
        printc("LIST request timed out\n", VGA_COLOR_RED);
        return;
    }

    if (!starts_with(reply.payload, "OK")) {
        printc("Unexpected reply\n", VGA_COLOR_RED);
        return;
    }

    u32 pos = 0;
    u32 lines = 0;
    u32 entries = 0;
    while (pos < reply.payload_len && lines < 64) {
        u32 end = pos;
        while (end < reply.payload_len && reply.payload[end] != '\n') end++;

        if (lines > 0 && end > pos) {
            const char *ls = (const char *)reply.payload + pos;
            const char *sp = ls;
            while ((u32)(sp - ls) < end - pos && *sp != ' ') sp++;

            if ((u32)(sp - ls) < end - pos) {
                printc("  ", color);
                for (u32 k = pos; k < (u32)(sp - (const char *)reply.payload); k++)
                    putchar(reply.payload[k], color);
                const char *sz = sp + 1;
                printf("  (%u bytes)\n", pull_parse_dec(&sz));
                entries++;
            }
        }
        pos = end + 1;
        lines++;
    }

    if (entries == 0)
        printc("No files on host\n", color);
}

// Asks the host for the size of a file, returns 0 on success
static int pull_get_size(const char *name, u32 *size) {
    char req[64];
    snprintf(req, sizeof(req), "SIZE %s", name);

    udp_reply_t reply;
    if (!pull_req_wait(req, &reply)) {
        printc("SIZE request timed out\n", VGA_COLOR_RED);
        return -1;
    }

    if (!starts_with(reply.payload, "OK")) {
        printc("File not found on host\n", VGA_COLOR_RED);
        return -1;
    }

    const char *p = (const char *)reply.payload + 2;
    while (*p == ' ') p++;
    *size = pull_parse_dec(&p);
    return 0;
}

static void cmd_hostfilesize(char *args, u8 color) {
    char fname[32];
    get_arg(args, 0, fname, 32);

    if (fname[0] == '\0') {
        printc("Usage: hostfilesize <name>\n", VGA_COLOR_RED);
        return;
    }

    u32 size;
    if (pull_get_size(fname, &size) != 0) return;

    printf("Host size of %s: %u bytes\n", fname, size);
}

static void cmd_pullhostfile(char *args, u8 color) {
    char remote[32];
    char local[PATH_MAX];

    get_arg(args, 0, remote, 32);
    get_arg(args, 1, local, PATH_MAX);
    if (remote[0] == '\0') {
        printc("Usage: pullhostfile <name> [local-path]\n", VGA_COLOR_RED);
        return;
    }
    if (local[0] == '\0')
        snprintf(local, sizeof(local), "/%s", remote);

    u32 total;
    if (pull_get_size(remote, &total) != 0) return;

    // Create the target file through the VFS
    struct vfs_inode* inode;
    int ret = vfs_lookup_path(local, &inode);
    if (ret == 0) {
        printf("%s already exists\n", local);
        return;
    }
    if (ret != -ENOENT ||
        vfs_create_path(local) != 0 ||
        vfs_lookup_path(local, &inode) != 0) {
        printc("Failed to create target file\n", VGA_COLOR_RED);
        return;
    }

    printf("Pulling %s (%u bytes) -> %s\n", remote, total, local);

    char req[64];
    udp_reply_t reply;
    u32 off = 0;
    u32 written = 0;
    u32 prev_len = 0;
    u32 stage_off = 0;
    char stats[48];

    while (off < total) {
        snprintf(req, sizeof(req), "GET %s %u", remote, (unsigned)off);

        if (!pull_req_wait(req, &reply)) {
            printc("\nGET request timed out\n", VGA_COLOR_RED);
            return;
        }

        if (!starts_with(reply.payload, "OK")) {
            printc("\nServer error on GET\n", VGA_COLOR_RED);
            return;
        }
        const char *p = (const char *)reply.payload + 2;
        while (*p == ' ') p++;
        u32 r_off = pull_parse_dec(&p);
        while (*p == ' ') p++;
        pull_parse_dec(&p);
        while (*p == ' ') p++;
        u32 r_len = pull_parse_dec(&p);

        int data_start = 0;
        while (data_start < reply.payload_len && reply.payload[data_start] != '\n')
            data_start++;
        data_start++;

        if (r_off != off) {
            printc("\nServer offset mismatch\n", VGA_COLOR_RED);
            return;
        }

        u32 avail = r_len;
        if (data_start + (int)avail > reply.payload_len)
            avail = (u32)(reply.payload_len - data_start);
        if (avail > PULL_STAGE_SIZE - stage_off)
            avail = PULL_STAGE_SIZE - stage_off;

        if (avail == 0) break;

        memcpy(pull_stage + stage_off, reply.payload + data_start, avail);
        stage_off += avail;

        if (stage_off >= PULL_STAGE_SIZE) {
            if (vfs_write(inode, pull_stage, stage_off, written) != stage_off) {
                printc("\nWrite failed (disk full?)\n", VGA_COLOR_RED);
                return;
            }
            written += stage_off;
            stage_off = 0;
        }
        off += avail;

        u32 dots = (u32)(((u64)off * 50) / total);
        u32 pct  = (u32)(((u64)off * 100) / total);
        int slen = snprintf(stats, sizeof(stats), "%u/%u bytes (%u%%)",
                            (unsigned)off, (unsigned)total, (unsigned)pct);

        for (u32 k = 0; k < prev_len; k++)
            putchar('\b', color);
        printc("[", color);
        for (u32 k = 0; k < dots; k++)
            printc(".", color);
        printc("] ", color);
        printc(stats, color);
        prev_len = 1 + dots + 2 + (u32)slen;
    }
    printc("\n", color);

    if (stage_off > 0 && vfs_write(inode, pull_stage, stage_off, written) != stage_off) {
        printc("Write failed (disk full?)\n", VGA_COLOR_RED);
        return;
    }

    printf("Saved %u bytes to %s\n", off, local);
}

static void cmd_runelf(char *args, u8 color) {
    char filename[PATH_MAX];
    get_arg(args, 0, filename, PATH_MAX);

    if (filename[0] == '\0') {
        printf("Usage: runelf <path>\n");
        return;
    }

    #if 0
    Buffer_t file = readfile(filename);
    if (!file.bytes) {
        printf("That file dosen't exists!\n");
        return;
    }
    elf_load_file(file.bytes);

    kfree(file.bytes);
    #endif
}

static void cmd_processes(char *args, u8 color) {
    (void)args;
    printf("Processes count: %d\n", nr_processes);
}

static void cmd_show_usb(char *args, u8 color) {
    (void)args;
    for (int i = 0; i < usb_devices_count; i++) {}
        // printf("%s USB (%02X:%02X.%x)\n", USBTypesTable[usb_devices[i].type], usb_devices[i].data.controller->bus, usb_devices[i].data.controller->slot, usb_devices[i].data.controller->func);
}

static void cmd_show_usb_info(char *_, u8 color) {
    // Shows info about every connected USB that is supported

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

static void cmd_showdrives(char *args, u8 color) {
    (void)args;
    for (int i = 0; i < 32; i++) { // Note: Hardcode size
        if (!get_kdrive(i)) continue;
        printf("%s - %s\n", get_kdrive(i)->sysname, get_kdrive(i)->name);
    }

    // TEMPORAL
    // struct filesystem* fs = get_kdrive(0)->partitions.partitions->fs;
    // if (fs)
    //     printf("Actual filesystem's drive: %s\n", fs->drive->name);
}

static void cmd_mounts(char *args, u8 color) {
    (void)args;
    for (int i = 0; i < 24; i++) {
        // if (!mounts[i]) continue;
        // printf("%s mounted on %s\n", mounts[i]->fs->volume_name, mounts[i]->mountpoint->name);
    }
}

static void cmd_cd(char *args, u8 color) {
    char path[PATH_MAX];
    get_arg(args, 0, path, PATH_MAX);

    if (path[0] == '\0') {
        printf("Actual path: %s\n", actual_path.path);
        printf("Usage: cd <path> (must be from the root directory)\n");
        return;
    }

    struct vfs_inode* inode;
    if (vfs_lookup_path(path, &inode) != 0) { // Other errors left inode uninitialized
        printf("Path not found\n");
        return;
    }
    if (inode->mode != VFS_DIR) {
        printf("That path isn't a directory\n");
        return;
    }

    strcpy(actual_path.path, path);
    actual_path.inode = inode;
}

static void cmd_remountdrive(char *args, u8 color) {
    struct kdrive* drive;
    char drive_name[16];
    int retval = 0;

    get_arg(args, 0, drive_name, 16);
    if (drive_name[0] == '\0') {
        printf("Usage: remountdrive <drive>\n");
        return;
    }

    if (find_and_get_drive(drive_name, &drive) != 0) {
        printf("There is no drive with that name\n");
        return;
    }

    if ((retval = drive_init_partitions(drive)) < 0)
        printf("Drive mounting failed\n");

    printf("Operation status code: %d\n", retval);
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
    char *cmd_name_ptr = (char *)cmd_input;
    char *args;

    // Split "name arg1 arg2..." into the command name and its arguments
    int len = 0;
    while (cmd_name_ptr[len] != ' ' && cmd_name_ptr[len] != '\0')
        len++;

    char name_buf[32];
    int name_len = len < 32 ? len : 31;
    for (int i = 0; i < name_len; i++) name_buf[i] = cmd_name_ptr[i];
    name_buf[name_len] = '\0';

    if (cmd_name_ptr[len] == ' ') {
        args = cmd_name_ptr + len + 1;
        while (*args == ' ') args++;
    } else {
        args = "";
    }

    if (len < 32) {
        for (int i = 0; i < num_commands; i++) {
            if (streq((unsigned char*)name_buf, commands[i].name)) {
                commands[i].func(args, color);
                return;
            }
        }
    }

    if (strlen((char*)cmd_input) != 0)
        printc("Unknown command. Type 'help' for available commands\n", color);
}
