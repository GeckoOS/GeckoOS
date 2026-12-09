#include <drivers/vga.h>
#include <fs/vfs.h>
#include <mem/mmu.h>
#include <partition/partition.h>
#include <sys/std.h>
#include <terminal/terminal.h>
#include <terminal/printf.h>
#include <sys/errno.h>
#include <fs/types/fat32.h>
#include <fs/fs.h>
#include <sys/types.h>

// Here because there isn't a file dedicated to these macros
#define EXT4_SIGNATURE_POS 0x438
#define EXT4_SIGNATURE1    0x53
#define EXT4_SIGNATURE2    0xEF

struct filesystem_type* identify_fs_type(struct kdrive* drive, struct partition* partition) {
    const u64 lba = partition->lba;
    u8 sector_buffer[512 * 3];

    struct filesystem_type* ret = kmalloc(sizeof(struct filesystem_type));
    // TODO: Memory check

    ret->type = FS_TYPE_NA;
    ret->driver = NULL;

    #ifdef CAUTIOUS
        // Check if that partition is in the drive's partitions
        for (int i = 0; i < drive->partitions.count; i++)
            if (&drive->partitions.partitions[i] == partition)
                goto identify;

        return ret;
identify:
    #endif

    drive->read(drive, lba, 2, sector_buffer);

    if (sector_buffer[FAT32_SIGNATURE_POS] == FAT32_SIGNATURE1 && sector_buffer[FAT32_SIGNATURE_POS + 1] == FAT32_SIGNATURE2) {
        vfs_fat32_init();
        ret->type = FS_TYPE_FAT32;
        ret->driver = fat32_drive_open;
    }
    if (sector_buffer[EXT4_SIGNATURE_POS] == EXT4_SIGNATURE1 && sector_buffer[EXT4_SIGNATURE_POS + 1] == EXT4_SIGNATURE2) {
        ret->type = FS_TYPE_EXT4;
        // No driver associated with ext4 for now
    }

    return ret;
}

struct filesystem *fs_partition_open(struct kdrive *drive, struct partition *partition)
{
    if (!partition->fs_driver) {
        #ifdef DEBUG
            dprintf("invalid partition\n");
        #endif
        return NULL;
    }

    if (!partition->fs_driver->driver) {
        printf("There is no driver associated with this filesystem (filesystem not supported)\n");
        #ifdef DEBUG
            dprintf("unsupported filesystem: %d\n", partition->fs_driver->type);
        #endif

        return NULL;
    }
    if (!partition->fs_driver->type) {
        printf("There is no filesystem in this partition\n");
        return NULL;
    }

    struct filesystem* ret = partition->fs_driver->driver(drive, partition);
    ret->fs_type = partition->fs_driver->type;
    partition->fs = ret;

	return ret;
}

int fsmount(struct kdrive* d) {
    struct partition* partition = NULL;
    for (int i = 0; i < d->partitions.count; i++) {
        if (IS_PARTITION_READ_ONLY((&d->partitions.partitions[i])) && IS_PARTITION_FORCE_WRITING((&d->partitions.partitions[i])))
            continue;

        fs_partition_open(d, &d->partitions.partitions[i]);
        partition = &d->partitions.partitions[i];
        if (d->partitions.partitions[i].fs) break;
    }
    if (!partition) {
        set_printf_color(VGA_COLOR_RED);
            printf("Filesystem mount failed. No partition available\n");
        set_printf_color(VGA_COLOR_WHITE);

        return -1;
    }

    if (!partition->fs || partition->fs->fs_type == FS_TYPE_NA) {
        set_printf_color(VGA_COLOR_RED);
            printf("Filesystem mount failed\n");
        set_printf_color(VGA_COLOR_WHITE);

        return -1;
    }

    printf("Filesystem mounted successfully with %s:%s.\n\n", d->sysname, d->partitions.partitions->sysname ? d->partitions.partitions->sysname : "N/A");
    memcpy(partition->fs->volume_name, d->sysname, sizeof(d->sysname));

    return 0;
}
