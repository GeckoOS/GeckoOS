#ifndef DRIVE_FS_H
#define DRIVE_FS_H


#include <partition/partition.h>
#include <drivers/drives.h>
#include <sys/types.h>

#define FILENAME_MAX 256
//Virtual file system

// Fileystem types
#define FS_TYPE_NA      0   // Not found / error
#define FS_TYPE_FAT32   1   // FAT32
#define FS_TYPE_EXT4    2   // EXT4
#define FS_TYPE_DEVFS   3   // DEVFS

// nfoxers - forward declaration to fix -Wvisibility
struct filesystem_file;
struct filesystem;
struct filesystem_dir;

typedef size_t (*fn_df_read)(struct filesystem_file *, size_t offset, size_t count, u8 *data);
typedef size_t (*fn_df_write)(struct filesystem_file *, size_t offset, size_t count, const u8 *data);

typedef struct filesystem_entries (*fn_get_entries)(struct filesystem_dir *);

typedef struct filesystem_entries (*fn_root_get_entries)(struct filesystem *);

typedef struct filesystem_dir *(*fn_get_root_entry)(struct filesystem *);

enum filesystem_entry_type
{
	ENTRY_FILE = 2,
	ENTRY_DIRECTORY = 1,
	ENTRY_LINK = 3,
};

struct filesystem_file
{
	enum filesystem_entry_type type;
	char name[FILENAME_MAX];
	struct filesystem *fs;
	size_t file_size;

	void *userdata1;
	size_t userdata2;
	size_t userdata3;
	size_t userdata4;
};

typedef struct filesystem_entries (*fs_get_dir_entries_t)(struct filesystem_dir*);

struct filesystem_dir
{
	enum filesystem_entry_type type;
	char name[FILENAME_MAX];
	struct filesystem *fs;
	void *userdata1;
	size_t userdata2;
	size_t userdata3;
	size_t userdata4;
	fs_get_dir_entries_t get_entries;
};

typedef union filesystem_entry
{
	enum filesystem_entry_type type;
	struct filesystem_dir dir;
	struct filesystem_file file;
} filesystem_entry;

struct filesystem_entries
{
	size_t count;
	filesystem_entry *entries;
};

struct filesystem
{
	char volume_name[32];

	struct kdrive *drive;
	struct partition* partition;

	void *userdata1;
	size_t userdata2;
	struct filesystem_dir root_dir;

	u32 fs_type;
	struct vfs_filesystem* vfs;
};

struct filesystem_type {
	struct filesystem* (*driver)(struct kdrive* drive, struct partition* partition);
	u32 type;
};

struct filesystem *fs_partition_open( struct kdrive *drive, struct partition *partition );

int partitions_alloc(struct kdrive* d);
struct filesystem_type* identify_fs_type(struct kdrive* drive, struct partition* partition);

#endif
