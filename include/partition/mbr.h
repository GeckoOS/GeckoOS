#ifndef MBR_H
#define MBR_H

#include <partition/partition.h>

#define MBR_PARTITIONS_COUNT 4

struct mbr_partition
{
	u8 flags;
	u32 chr_start: 24;
	u8 type;
	u32 chr_end: 24;
	u32 lba;
	u32 size;
};

typedef struct mbr_partition mbr_t[4];

#endif
