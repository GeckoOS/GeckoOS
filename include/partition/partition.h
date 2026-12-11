#ifndef PARTITION_H
#define PARTITION_H

#include <sys/types.h>

#define PARTITION_FLAG_READ_ONLY      1
#define PARTITION_FLAG_FORCE_WRITING  2
#define PARTITION_FLAG_BOOTABLE       4
#define PARTITION_FLAG_HIDDEN         8
#define PARTITION_FLAG_AUTOMOUNT      10

#define IS_PARTITION_READ_ONLY(partition)		(partition->flags & PARTITION_FLAG_READ_ONLY)
#define IS_PARTITION_FORCE_WRITING(partition)	(partition->flags & PARTITION_FLAG_FORCE_WRITING)

struct partition
{
	char* sysname;
	struct filesystem_type* fs_driver;
	u64 lba;
	u64 size;

	u8 flags;
	/*
		BIT      REASON

		0		 Read Only
		1		 Force writing, This bit ignores read only bit
		2		 Bootable
		3		 Hidden
		4		 Automount
		And the rest are unused
	*/
	u8 disabled : 1;
	struct gpt_partition_extra* gpt; // More information about the partition (This is only used in GPT disks)
	struct filesystem* fs;
};

enum partition_type_t
{
	PARTITION_NONE, // Or RAW
	PARTITION_MBR,
	PARTITION_GPT,
	PARTITION_GPT_SECURITY_PARTITION,

	PARTITION_ERROR = 0xFF
};

struct partition_table_t
{
	u8 count;
	void* info; // For GPT Disks

	enum partition_type_t type;
	struct partition *partitions;
};

#endif
