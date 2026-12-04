#pragma once

#include <sys/types.h>

#define GPT_SECURITY_PARTITION_TYPE 0xEE
#define GPT_HEADER_LBA 1
#define GPT_PARTITIONS_END_LBA 33

struct gpt_partition_extra {
	u128 type, guid;
	char* name;
};

struct gpt_partition_header {
	u64 signature;
	u32 revision;
	u32 header_size;
	u32 crc32;
	u32 reserved;

	// LBAs
	u64 current_lba;
	u64 backup_lba;
	u64 first_usable_lba;
	u64 last_usable_lba;

	u128 guid;

	u64 partitions_starting_lba;
	u32 partitions_count;
	u32 partitions_size;
	u32 partition_array_crc32;

	// Reserved
} __attribute__((packed));

struct gpt_info {
	u128 guid;
};

struct gpt_partition
{
	u128 type_guid;
    u128 guid;

	u64 lba_start;
	u64 lba_end;
    u64 flags;
	char partition_name[72]; // This is UTF-16LE (32 characters in total)
} __attribute__((packed));