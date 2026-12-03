#ifndef PARTITION_H
#define PARTITION_H

#include <sys/types.h>

struct partition_t
{
	char* sysname;
	u8 type;
	u64 lba;
	u64 size;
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
	struct partition_t *partitions;
};

#endif
