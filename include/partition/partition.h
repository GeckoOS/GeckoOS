#ifndef PARTITION_H
#define PARTITION_H

#include <sys/types.h>

#define IS_PARTITION_READ_ONLY(partition) (partition->flags & 1)
#define IS_PARTITION_FORCE_WRITING(partition) (partition->flags & 2)

struct partition
{
	char* sysname;
	struct filesystem_type* fs_type;
	u64 lba;
	u64 size;

	u8 flags;
	/*
		BIT      REASON

		0		 Read Only
		1		 Force writing, This bit ignores read only bit
		2		 Bootable
		And the rest are unused
	*/
	struct gpt_partition_extra* gpt; // More information about the partition (This is only used in GPT disks)
	struct drive_fs* fs;
};

enum partition_type_t
{
	PARTITION_NONE, // Or RAW
	PARTITION_MBR,
	PARTITION_GPT,
	PARTITION_GPT_SECURITY_PARTITION
};

struct partition_table_t
{
	u8 count;
	void* info; // For GPT Disks

	enum partition_type_t type;
	struct partition *partitions;
};

#endif
