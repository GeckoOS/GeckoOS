#ifndef COMMANDS_H
#define COMMANDS_H

#include <sys/types.h>

typedef struct {
    char *name;
    void (*func)(char *args, u8 color);
} Command;

// System
static void cmd_help(char *args, u8 color);
static void cmd_hello(char *args, u8 color);
static void cmd_contributors(char *args, u8 color);
static void cmd_clear(char *args, u8 color);
static void cmd_version(char *args, u8 color);
static void cmd_chars(char *args, u8 color);
static void cmd_uptime(char *args, u8 color);
static void cmd_meminfo(char *args, u8 color);
static void cmd_lspci(char *args, u8 color);

// Keyboard
static void cmd_setkeyswe(char *args, u8 color);
static void cmd_setkeyus(char *args, u8 color);
static void cmd_setkeyuk(char *args, u8 color);

// Timer / power
static void cmd_sleep5(char *args, u8 color);
static void cmd_print_ticks(char *args, u8 color);
static void cmd_reboot(char *args, u8 color);

// Scripting
static void cmd_gk(char *args, u8 color);
static void cmd_gk_run_file(const char* filename, u8 color);

// Filesystem
static void cmd_fsmount(char *args, u8 color);
static void cmd_ls(char *args, u8 color);
static void cmd_cat(char *args, u8 color);
static void cmd_fsinfo(char *args, u8 color);
static void cmd_touch(char *args, u8 color);
static void cmd_rm(char *args, u8 color);
static void cmd_cp(char *args, u8 color);
static void cmd_mv(char *args, u8 color);
static void cmd_mkdir(char *args, u8 color);
static void cmd_echo(char *args, u8 color);
static void cmd_write(char *args, u8 color);
static void cmd_runelf(char *args, u8 color);
static void cmd_showdrives(char *args, u8 color);
static void cmd_mounts(char *args, u8 color);
static void cmd_cd(char *args, u8 color);
static void cmd_remountdrive(char *args, u8 color);

// Network
static void cmd_ping(char *args, u8 color);
static void cmd_udpsend(char *args, u8 color);
static void cmd_dns(char *args, u8 color);
static void cmd_listhostfiles(char *args, u8 color);
static void cmd_hostfilesize(char *args, u8 color);
static void cmd_pullhostfile(char *args, u8 color);

// Processes
static void cmd_processes(char *args, u8 color);

// usb
static void cmd_show_usb(char *args, u8 color);
static void cmd_show_usb_info(char *args, u8 color);

// Dispatcher
static int streq(unsigned char *a, char *b);
void run_command(unsigned char *input, u8 color);

#endif
