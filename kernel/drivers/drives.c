#include <sys/types.h>
#include <partition/partition.h>
#include <drivers/drives.h>
#include <mem/mmu.h>
#include <sys/std.h>
#include <terminal/terminal.h>
#include <terminal/printf.h>
#include <partition/mbr.h>
#include <partition/gpt.h>
#include <fs/fs.h>
#include <sys/math.h>

#define CRC32_FAST
#include <drivers/crc32.h>

/*
	drives.c

	This file decides whether a disk is GPT, MBR or RAW and gets
	its partitions
*/

static char sysname[10];
struct kdrive* drives[32];

#define IS_MBR(sector) (sector[510] == 0x55 && sector[511] == 0xAA)
#define IS_GPT(header) (header.signature == 0x5452415020494645ULL)

static int check_gpt_crc32(struct kdrive *drive, const struct gpt_partition_header* header) {
	// The CRC covers header_size bytes of the on-disk header, which can be bigger than our struct
	u8 raw[512];
	u32 crc = header->crc32;

	memcpy(raw, drive->sector_buffer, header->header_size);
	((struct gpt_partition_header*)raw)->crc32 = 0;

	return crc32(raw, header->header_size) == crc;
}

static int get_gpt_header(struct kdrive *drive, struct gpt_partition_header* gpt_header) {
	int tried_backup = 0;
	u64 backup_lba = 0;
repeat: // If the CRC32 check failed or the header size isn't right, try again with the backup header
	// drive->sector_buffer still holds the GPT header
	memcpy(gpt_header, drive->sector_buffer, sizeof(struct gpt_partition_header));

	if (gpt_header->signature != 0x5452415020494645)
		goto backup;
	if (gpt_header->header_size < sizeof(struct gpt_partition_header) ||
	    gpt_header->header_size > drive->sector_size || gpt_header->header_size > sizeof(drive->sector_buffer))
		goto backup;
	if (gpt_header->partitions_size < sizeof(struct gpt_partition) || gpt_header->partitions_size > drive->sector_size)
		goto backup;
	if (!check_gpt_crc32(drive, gpt_header))
		goto backup;

	#ifdef DEBUG
		dprintf("gpt header%s is ok\n", gpt_header->current_lba != GPT_HEADER_LBA ? " (backup header)" : "");
	#endif

	return 0;

backup:
	#ifdef DEBUG
		dprintf("main header is corrupted, trying backup header\n");
	#endif

	if (!tried_backup) // Remember where the backup is before the main header gets overwritten
		backup_lba = gpt_header->backup_lba;

	// Only use backup_lba from the main header if it passed the signature check, otherwise it's garbage;
	// fall back to the last sector of the disk
	if (gpt_header->signature != 0x5452415020494645 || backup_lba == 0 || backup_lba >= drive->size_in_sectors)
		backup_lba = drive->size_in_sectors - 1;

	if (tried_backup) {
		#ifdef DEBUG
			dprintf("both headers are corrupted\n");
		#endif

		goto corrupted; // Go to corrupted if we already are in the backup header
	}

	tried_backup = 1;
	drive->read(drive, backup_lba, 1, drive->sector_buffer);

	goto repeat;
corrupted:
	#ifdef DEBUG
		dprintf("gpt headers are corrupted\n");
	#endif

	return -ERR_CORRUPT_HEADER;
}

/*
	Loads GPT partitions
*/
static int load_gpt_parameters(struct kdrive *drive) {
	struct partition disk_partitions[128];
	memset(disk_partitions, 0, sizeof(disk_partitions));

	struct partition* partition_pointer;
	u8 disk_partitions_count = 0;

	memset(disk_partitions, 0, sizeof(disk_partitions));

	struct gpt_partition_header header;
	struct gpt_partition* partitions;
	struct gpt_partition* partition;
	struct gpt_info* extra_info;
	u64 size; // Of partitions
	u8 partition_name_size;
	int retval;
	int partitions_count;

	partition_name_size = sizeof(partition->partition_name) / 2;
	if ((retval = get_gpt_header(drive, &header)) == -ERR_CORRUPT_HEADER)
		return retval;

	extra_info = kmalloc(sizeof(struct gpt_info));
	// TODO: Memory check
	extra_info->guid = header.guid;

	drive->partitions.info = extra_info;
	#ifdef DEBUG
		dprintf("disk guid is %s\n", get_guid_text(header.guid));
	#endif

	// Entries can be bigger than our struct (partitions_size), so index them by bytes
	partitions_count = drive->sector_size / header.partitions_size; // Per sector
	size = header.partitions_size * partitions_count;
	partitions = kmalloc(size);
	if (!partitions)
		return -ERR_CORRUPT_HEADER;

	u32 entries_left = header.partitions_count;
	u64 lba_end = header.partitions_starting_lba + (entries_left + partitions_count - 1) / partitions_count;

	for (u64 lba = header.partitions_starting_lba; lba < lba_end && entries_left; lba++) {
		drive->read(drive, lba, 1, drive->sector_buffer);
		memcpy(partitions, drive->sector_buffer, size);

		for (int x = 0; x < partitions_count && entries_left; x++, entries_left--) {
			partition = (struct gpt_partition*)((u8*)partitions + (u64)x * header.partitions_size);
			if (compare128(partition->type_guid, (u128){0, 0})) // Unused entries have a zero type GUID
				continue;
			if (disk_partitions_count >= sizeof(disk_partitions) / sizeof(disk_partitions[0]))
				break;

			partition_pointer = &disk_partitions[disk_partitions_count];

			// TODO: Check partitions array entries CRC32
			partition_pointer->lba = partition->lba_start;
			partition_pointer->size = (partition->lba_end - partition->lba_start) + 1;

			if (partition->flags & (1ULL << 60)) // GPT attribute 60: Read-only
				disk_partitions[disk_partitions_count].flags |= 1 << 0;
			if (partition->flags & (1ULL << 2))  // GPT attribute 2: Legacy BIOS bootable
				disk_partitions[disk_partitions_count].flags |= 1 << 2;
			#ifdef DEBUG
			;
				if (partition_pointer->flags & (1L << 60))
					dprintf("partition is read only\n");
				if (partition_pointer->flags & (1L << 2))
					dprintf("partition has the legacy bios bootable bit\n");
			#endif

			partition_pointer->gpt = kmalloc(sizeof(struct gpt_partition_extra));
			// TODO: Memory check
			partition_pointer->gpt->type = partition->type_guid;
			partition_pointer->gpt->guid = partition->guid;

			partition_pointer->gpt->name = kmalloc(partition_name_size); // partition->partition_name is UTF16 (we want UTF8)
			// TODO: Memory check
			memset(partition_pointer->gpt->name, 0, partition_name_size);

			#if 0 // TODO: Convert UTF16 to something that we can fucking read
				// Gets the partition name
				for (int i = 0; i < sizeof(partition->partition_name); i++) {
					disk_partitions[disk_partitions_count].gpt->name[i ? i / 2 : i] = partition->partition_name[i];
				}

				#ifdef DEBUG
					dprintf("partition name is %s\n", disk_partitions[disk_partitions_count].gpt->name);
				#endif
			#endif

			npf_snprintf(sysname, 10, "gp%x", disk_partitions_count); // GPT Partition
			partition_pointer->sysname = strdup(sysname);
			disk_partitions_count++;
		}
	}
	if (disk_partitions_count == 0) { // GPT disk dosen't have partitions, use the whole disk
		npf_snprintf(sysname, 10, "gwp%x", disk_partitions_count); // Partition Whole Partition
		disk_partitions[0].sysname = strdup(sysname);
		disk_partitions[0].size = drive->size_in_sectors;
		disk_partitions[0].lba = 34; // After the partitions

		disk_partitions_count++;
	}

	kfree(partitions);

	u64 s = sizeof(struct partition) * disk_partitions_count;
	drive->partitions.partitions = kmalloc(s);
	// TODO: Memory check
	drive->partitions.count = disk_partitions_count;
	memcpy(drive->partitions.partitions, disk_partitions, s);

	return 0;
}

/*
	Loads MBR partitions
*/
static int load_mbr_parameters(struct kdrive *drive) {
	mbr_t mbr_partitions;

	memcpy(mbr_partitions, drive->sector_buffer + 446, sizeof(mbr_partitions));

	// One partition_t per MBR entry (sizeof(mbr_partitions) is the size of the on-disk entries)
	u64 alloc_size = sizeof(struct partition) * MBR_PARTITIONS_COUNT;
	drive->partitions.partitions = kmalloc(alloc_size);
	if (!drive->partitions.partitions)
		return -ERR_CORRUPT_HEADER;
	memset(drive->partitions.partitions, 0, alloc_size);

	for (int i = 0; i < MBR_PARTITIONS_COUNT; i++) {
		const struct mbr_partition partition = mbr_partitions[i];
		if (!partition.type)
			continue;

		struct partition *p = &drive->partitions.partitions[drive->partitions.count++];

		p->lba  = partition.lba;
		p->size = partition.size;

		npf_snprintf(sysname, 10, "mp%x", i);
		p->sysname = strdup(sysname);
	}

	if (drive->partitions.count == 0) { // If the disk dosen't have partitions, use the whole disk as the partition
		drive->partitions.count++;

		drive->partitions.partitions[0].lba  = 0;
		drive->partitions.partitions[0].size = drive->size_in_sectors;
		drive->partitions.partitions[0].sysname = strdup("mwp0"); // MBR Whole Partition
	}

	return 0;
}

/*
	Loads RAW partitions
*/
static int load_raw_parameters(struct kdrive *drive) {
	drive->partitions.partitions = kmalloc(sizeof(struct partition));
	if (!drive->partitions.partitions)
		return -ERR_CORRUPT_HEADER;
	memset(drive->partitions.partitions, 0, sizeof(struct partition));

	drive->partitions.partitions[0].lba  = 0;
	drive->partitions.partitions[0].size = drive->size_in_sectors;
	drive->partitions.partitions[0].sysname = strdup("rwp0");

	npf_snprintf(sysname, 10, "rp%x", 0); // RAW Partition
	drive->partitions.partitions[0].sysname = strdup(sysname);
	drive->partitions.count++;

	return 0;
}

/*
 * Checks if a drive uses GPT, MBR or RAW
 * returns PARTITION_ERROR if error
 */
static enum partition_type_t get_drive_type(struct kdrive *drive) {
	struct gpt_partition_header gpt_header;

	drive->partitions.count = 0;

	if (drive->read(drive, GPT_HEADER_LBA, 1, drive->sector_buffer) <= 0)
        return PARTITION_ERROR;
	memcpy(&gpt_header, drive->sector_buffer, sizeof(gpt_header));

	if (!IS_GPT(gpt_header)) goto mbr; /* MBR as GPT's fallback */

	return drive->partitions.type = PARTITION_GPT;
mbr:
    if (drive->read(drive, 0, 1, drive->sector_buffer) <= 0)
        return PARTITION_ERROR;

	if (!IS_MBR(drive->sector_buffer)) goto raw; /* RAW as MBR's fallback */

	return drive->partitions.type = PARTITION_MBR;
raw:
	return drive->partitions.type = PARTITION_NONE;
}

static int load_parameters( struct kdrive *drive )
{
	int retval = -ERR_CORRUPT_HEADER;

	switch (get_drive_type(drive)) {
		case PARTITION_GPT:
			retval = load_gpt_parameters(drive);
			break;
		case PARTITION_MBR:
			retval = load_mbr_parameters(drive);
			break;
		case PARTITION_NONE:
			retval = load_raw_parameters(drive);
			break;
		case PARTITION_ERROR:
		    goto err;
		default:
			break;
	}

	#ifdef DEBUG
		if (retval != 0) {
			dprintf("disk reading failed: %d\n", retval);
		}

		dprintf("disk has %d partitions and is %d (the type)\n", drive->partitions.count, drive->partitions.type);
	#endif

	// Now identify the filesystem of every partition
	for (int i = 0; i< drive->partitions.count; i++)
		drive->partitions.partitions[i].fs_driver = identify_fs_type(drive, &drive->partitions.partitions[i]);

	return retval;
err:
    DISABLE_DRIVE(drive);
    memset(&drive->partitions, 0, sizeof(drive->partitions));

    return -ERR_DRIVE_READ;
};

int drive_init_partitions(struct kdrive* drive) {
    if (drive->partitions.partitions) {
#ifdef DEBUG
        dprintf("drive has memory allocated for partitions, freeing it...\n");
#endif
        kfree(drive->partitions.partitions);
    }

    return load_parameters(drive);
}

void register_kdrive(struct kdrive* drive) {
    #ifdef DEBUG
        dprintf("a new drive has been added; {name: \"%s\"}\n", drive->name);
    #endif

	int retval, i;
	for (i = 0; i < 32; i++) {
		if (drives[i]) continue;

		drives[i] = drive;
		npf_snprintf(drive->sysname, sizeof(drive->sysname), "gkd%d", i); // gkd = geckos drive

		retval = drive_init_partitions(drive);
		if (retval < 0)
		    DRIVE_SET_ERROR(drive, -retval);
#ifdef DEBUG
		if (IS_DRIVE_DISABLED(drive))
		    dprintf("drive is disabled\n");
		u16 err = DRIVE_GET_ERROR(drive);
		if (err)
		    dprintf("drive error code: %d\n", err);
#endif

		break;
	}
}

struct kdrive *get_kdrive( int i )
	{ return (i >= 0 && i < 32) ? drives[i] : NULL; }

/*
 * Looks for a drive by its sysname
 * Returns 0 if it was found, if not, -1
 */
int find_and_get_drive(char name[16], struct kdrive** drive) {
    for (int i = 0; i < 32; i++) {
        if (!drives[i]) continue;

        if (strcmp(name, drives[i]->sysname) == 0) {
            (*drive) = drives[i];
            return 0;
        }
    }
    return -1;
}
