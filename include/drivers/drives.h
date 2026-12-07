#ifndef DRIVES_H
#define DRIVES_H

#include <sys/types.h>
#include <partition/partition.h>

#define DRIVE_SET_ERROR(drive, error) ((drive)->flags |= (((error) & 0xFF) << 2)) // Bits 2 - 9

#define ERR_CORRUPT_HEADER 1

struct kdrive_t;

typedef ssize_t (*kdrive_read_sectors)(struct kdrive_t *drive, u64 lba, size_t count, u8 *buf);
typedef ssize_t (*kdrive_write_sectors)(struct kdrive_t *drive, u64 lba, size_t count, const u8 *buf);

// Drive struct representation
struct kdrive_t
{
	char name[64];
	char sysname[16];

	u32 sector_size;
	u64 size_in_sectors;
	u64 userdata1;
	u32 userdata2;

	struct partition_table_t partitions;
	kdrive_read_sectors read;
	kdrive_write_sectors write;

	struct drive_fs_t* fs;

	u32 flags : 10;
	/*
		BIT     REASON

		0	    Disabled
		2 - 9   Error value (0 when no errors)
	*/

	u8 sector_buffer[512];
};

// Registers a drive
void register_kdrive( struct kdrive_t* drive );
// Gets a certain drive
struct kdrive_t *get_kdrive( int i );

#endif
