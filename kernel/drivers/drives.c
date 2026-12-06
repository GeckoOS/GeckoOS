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

static int check_gpt_crc32(struct gpt_partition_header* header) {
	u32 crc = header->crc32;
	u32 ret;

	header->crc32 = 0;
	ret = crc32((const u8*)header, header->header_size);
	header->crc32 = crc;

	return ret == crc;
}

static int get_gpt_header(struct kdrive *drive, struct gpt_partition_header* gpt_header) {
repeat: // If the CRC32 check failed or the header size isn't right, try again with the backup header
	// drive->sector_buffer still holds the GPT header
	memcpy(gpt_header, drive->sector_buffer, sizeof(struct gpt_partition_header));

	if (gpt_header->header_size < sizeof(struct gpt_partition_header) || gpt_header->header_size > drive->sector_size)
		goto backup;
	if (!check_gpt_crc32(gpt_header))
		goto backup;
	if (gpt_header->signature != 0x5452415020494645)
		goto backup;

	#ifdef DEBUG
		dprintf("gpt header%s is ok\n", gpt_header->current_lba != GPT_HEADER_LBA ? " (backup header)" : "");
	#endif

	return 0;

backup:
	#ifdef DEBUG
		dprintf("main header is corrupted, trying backup header\n");
	#endif

	if (gpt_header->current_lba != GPT_HEADER_LBA) {
		#ifdef DEBUG
			dprintf("both headers are corrupted\n");
		#endif

		goto corrupted; // Go to corrupted if we already are in the backup header
	}

	drive->read(drive, gpt_header->backup_lba, 1, drive->sector_buffer);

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

	partitions_count = drive->sector_size / header.partitions_size;
	size = header.partitions_size * partitions_count;
	partitions = kmalloc(size);

	for (u64 lba = header.partitions_starting_lba; lba < GPT_PARTITIONS_END_LBA; lba++) {
		drive->read(drive, lba, 1, drive->sector_buffer);
		memcpy(partitions, drive->sector_buffer, size);

		for (int x = 0; x < partitions_count; x++) {
			partition = &partitions[x];
			if (compare128(partition->guid, (u128){0, 0}))
				continue;

			partition_pointer = &disk_partitions[disk_partitions_count];

			// TODO: Check partitions array entries CRC32
			partition_pointer->lba = partition->lba_start;
			partition_pointer->size = (partition->lba_end - partition->lba_start) + 1;

			partition_pointer->flags |= (partition->flags & (1L << 60)) >> 60; // Check the Read-only bit
			partition_pointer->flags |= (partition->flags & (1L << 62)) >> 59; // Check the Hidden bit
			partition_pointer->flags |= !((partition->flags & (1L << 63)) >> 58); // Check the Automount bit
			partition_pointer->flags |= (partition->flags & (1L << 1)) << 1; // Check the Legacy BIOS Bootable bit
			#ifdef DEBUG
				if (partition_pointer->flags & (1L << 60))
					dprintf("partition is read only\n");
				if (partition_pointer->flags & (1L << 62))
					dprintf("partition has the hidden bit\n");
				if (partition_pointer->flags & (1L << 63))
					dprintf("partition has the not automount bit\n");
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

	drive->partitions.partitions = kmalloc(sizeof(mbr_partitions));
	memset(drive->partitions.partitions, 0, sizeof(mbr_partitions));

	for (int i = 0; i < MBR_PARTITIONS_COUNT; i++) {
		const struct mbr_partition partition = mbr_partitions[i];
		if (!partition.type)
			continue;

		drive->partitions.count++;

		drive->partitions.partitions[i].lba = mbr_partitions->lba;
		drive->partitions.partitions[i].size = mbr_partitions->size;
		drive->partitions.partitions[i].flags |= (mbr_partitions->flags & (1 << 7)) >> 5; // Check the Legacy BIOS Bootable bit

		npf_snprintf(sysname, 10, "mp%x", i);
		drive->partitions.partitions[i].sysname = strdup(sysname);
	}

	if (drive->partitions.count == 0) { // If the disk dosen't have partitions, use the whole disk as the partition
		drive->partitions.count++;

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
	drive->partitions.partitions[0].lba  = 0;
	drive->partitions.partitions[0].size = drive->size_in_sectors;

	npf_snprintf(sysname, 10, "rp%x", 0); // RAW Partition
	drive->partitions.partitions[0].sysname = strdup(sysname);

	return 0;
}

static enum partition_type_t get_drive_type(struct kdrive *drive) {
	struct gpt_partition_header gpt_header;

	drive->partitions.count = 0;

	drive->read(drive, GPT_HEADER_LBA, 1, drive->sector_buffer);
	memcpy(&gpt_header, drive->sector_buffer, sizeof(gpt_header));

	if (!IS_GPT(gpt_header)) goto mbr; /* MBR as GPT's fallback */

	return drive->partitions.type = PARTITION_GPT;
mbr:
	drive->read(drive, 0, 1, drive->sector_buffer);

	if (!IS_MBR(drive->sector_buffer)) goto raw; /* RAW as MBR's fallback */

	return drive->partitions.type = PARTITION_MBR;
raw:
	return drive->partitions.type = PARTITION_NONE;
}

static int load_parameters( struct kdrive *drive )
{
	int retval;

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
		default:
			break;
	}

	#ifdef DEBUG
		if (retval != 0) {
			dprintf("disk reading failed: %d\n", retval);
			return retval;
		}

		dprintf("disk has %d partitions and is %d\n", drive->partitions.count, drive->partitions.type);
	#endif

	// Now identify the filesystem of every partition
	for (int i = 0; i< drive->partitions.count; i++)
		drive->partitions.partitions[i].fs_driver = identify_fs_type(drive, &drive->partitions.partitions[i]);

	return retval;
};

void register_kdrive(struct kdrive* drive) {
    #ifdef DEBUG
        dprintf("a new drive has been added; {name: \"%s\"}\n", drive->name);
    #endif

	int i;
	for (i = 0; i < 32; i++) {
		if (drives[i]) continue;

		drives[i] = drive;
		npf_snprintf(drive->sysname, sizeof(drive->sysname), "gkd%d", i); // gkd = geckos drive

		DRIVE_SET_ERROR(drives[i], -load_parameters(drive));

		break;
	}
}

struct kdrive *get_kdrive( int i )
	{ return drives[i]; }
