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

struct drive_fs_t* fss[16];
int actual_fs = 0;

// Here because there isn't a file dedicated to these macros
#define EXT4_SIGNATURE_POS 0x438
#define EXT4_SIGNATURE1    0x53
#define EXT4_SIGNATURE2    0xEF

u32 identify_fs_type(struct kdrive_t* drive, struct partition* partition) {
    const u64 lba = partition->lba;
    u8 sector_buffer[512 * 3];

    #ifdef CAUTIOUS
        // Check if that partition is in the drive's partitions
        for (int i = 0; i < drive->partitions.count; i++)
            if (&drive->partitions.partitions[i] == partition)
                goto identify;
        
        return FS_TYPE_NA;
identify:
    #endif

    drive->read(drive, lba, 3, sector_buffer);

    if (sector_buffer[FAT32_SIGNATURE_POS] == FAT32_SIGNATURE1 && sector_buffer[FAT32_SIGNATURE_POS + 1] == FAT32_SIGNATURE2)
        return FS_TYPE_FAT32;
    if (sector_buffer[EXT4_SIGNATURE_POS] == EXT4_SIGNATURE1 && sector_buffer[EXT4_SIGNATURE_POS + 1] == EXT4_SIGNATURE2)
        return FS_TYPE_EXT4;

    return FS_TYPE_NA;
}

struct drive_fs_t *fs_partition_open(struct kdrive_t *drive, struct partition *partition)
{
    if (!partition) return NULL;

	switch (partition->type) {
        case FS_TYPE_FAT32:
            vfs_fat32_init();
            return fat32_drive_open(drive, partition);
        default:
            #ifdef DEBUG
                dprintf("unsupported filesystem: %d\n", partition->type);
            #endif
            break;
	}

	return 0;
}



int fsmount(struct kdrive_t* d) {
    int i = 0;
    while (i < 16) {
        if (fss[i++]) continue;
        break;
    }

    d->fs = fss[i] = fs_partition_open(d, &d->partitions.partitions[0]);
    if (!fss[i]) {
        set_printf_color(VGA_COLOR_RED);
            printf("Filesystem mount failed. %s is an invalid FAT32 drive\n", d->sysname);
        set_printf_color(VGA_COLOR_WHITE);

        kfree(d->partitions.partitions);
        return -1;
    }
    printf("Filesystem mounted successfully with %s:%s.\n\n", d->sysname, d->partitions.partitions->sysname ? d->partitions.partitions->sysname : "N/A");
    memcpy(fss[i]->volume_name, d->sysname, sizeof(d->sysname));
    actual_fs = i;

    return 0;
}