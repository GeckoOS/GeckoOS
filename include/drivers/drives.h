#ifndef DRIVES_H
#define DRIVES_H

#include <sys/types.h>
#include <partition/partition.h>

// Bits and shifts
#define DRIVE_DISABLE_BIT 1

#define DRIVE_ERROR_SHIFT 1

// The error field is 8 bits long
#define DRIVE_SET_ERROR(drive, error) ((drive)->flags |= (((error) & 0xFF) << DRIVE_ERROR_SHIFT)) // Bits 1 - 9
#define DRIVE_GET_ERROR(drive) (((drive)->flags & ~3) >> DRIVE_ERROR_SHIFT)

#define DISABLE_DRIVE(drive) (drive->flags |= DRIVE_DISABLE_BIT)

#define IS_DRIVE_DISABLED(drive) (drive->flags & DRIVE_DISABLE_BIT)

// Errors
#define ERR_CORRUPT_HEADER 1
#define ERR_DRIVE_READ     2

struct kdrive;

/*
 * These functions should return -1 if error
 */
typedef ssize_t (*kdrive_read_sectors)(struct kdrive *drive, u64 lba, size_t count, u8 *buf);
typedef ssize_t (*kdrive_write_sectors)(struct kdrive *drive, u64 lba, size_t count, const u8 *buf);

struct kdrive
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

	u32 flags : 10;
	/*
		BIT     REASON

		0	    Disabled
		1 - 9  Error value (0 when no errors)
	*/

	u8 sector_buffer[512];
};

void register_kdrive( struct kdrive* drive );
int drive_init_partitions(struct kdrive* drive);
int find_and_get_drive(char name[16], struct kdrive** drive);

struct kdrive *get_kdrive( int i );

#endif
