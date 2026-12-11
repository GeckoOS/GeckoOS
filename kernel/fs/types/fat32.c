// Code created by Ember2819, with assistance from Claude Sonnet 4.6.
// All code was manually reviewed and tested.
// Scope of AI usage:
// Help with transforming FAT16 to FAT32 and help with debugging

#include <fs/types/fat32.h>
#include <limits.h>
#include <mem/mmu.h>
#include <sys/std.h>
#include <stddef.h>
#include <terminal/terminal.h>
#include <terminal/printf.h>
#include <colors.h>
#include <partition/partition.h>
#include <fs/fs.h>
#include <drivers/drives.h>
#include <sys/types.h>
#include <sys/errno.h>

#define IS_CLUSTER_VALID(x) (x >= 2 && x < FAT32_CLUSTER_BAD)

#define RO_MACRO(fs) if (IS_PARTITION_READ_ONLY(fs->partition) && !IS_PARTITION_FORCE_WRITING(fs->partition)) return -ENODEV; // Partition in read only and force writing is disabled

typedef struct __attribute__((packed)) {
    u8  name[8];
    u8  ext[3];
    u8  attributes;
    u8  reserved;
    u8  create_time_tenth;
    u16 create_time;
    u16 create_date;
    u16 access_date;
    u16 first_cluster_high;
    u16 write_time;
    u16 write_date;
    u16 first_cluster_low;
    u32 file_size;
} FAT32_DirEntry;

#define FAT32_ATTR_READ_ONLY  0x01
#define FAT32_ATTR_HIDDEN     0x02
#define FAT32_ATTR_SYSTEM     0x04
#define FAT32_ATTR_VOLUME_ID  0x08
#define FAT32_ATTR_DIRECTORY  0x10
#define FAT32_ATTR_ARCHIVE    0x20
#define FAT32_ATTR_LFN        0x0F

#define FAT32_ENTRY_FREE      0xE5
#define FAT32_ENTRY_END       0x00

#define FAT32_CLUSTER_FREE    0x00000000UL
#define FAT32_CLUSTER_BAD     0x0FFFFFF7UL
#define FAT32_CLUSTER_EOC     0x0FFFFFF8UL  // 0x0FFFFFF8 – 0x0FFFFFFF = EOC
#define FAT32_CLUSTER_MASK    0x0FFFFFFFUL

#define FAT32_MAX_FILENAME    13

static u8 sector_buf[512];

static u32 dir_entry_cluster(const FAT32_DirEntry *e) {
    return ((u32)e->first_cluster_high << 16) | e->first_cluster_low;
}

static u32 cluster_to_lba(FAT32_Volume *pvol, u32 cluster) {
    return pvol->data_lba + ((cluster - 2) * pvol->bpb.sectors_per_cluster);
}

u32 fat32_next_cluster(struct kdrive *drive, FAT32_Volume *pvol,
                                   u32 cluster)
{
    u32 fat_offset  = cluster * 4;
    u32 fat_sector  = pvol->fat_lba + (fat_offset / drive->sector_size);
    u32 byte_offset = fat_offset % drive->sector_size;

    if (drive->read((void*)drive, fat_sector, 1, sector_buf) < 0)
        return FAT32_CLUSTER_BAD;

    u32 entry = *(u32 *)(sector_buf + byte_offset) & FAT32_CLUSTER_MASK;
    return entry;
}

static int fat32_write_fat(struct kdrive *drive, FAT32_Volume *pvol,
                           u32 cluster, u32 value)
{
    u32 fat_offset  = cluster * 4;
    u32 fat_sector  = pvol->fat_lba + (fat_offset / drive->sector_size);
    u32 byte_offset = fat_offset % drive->sector_size;
    u8  tmp[512];

    if (drive->read((void*)drive, fat_sector, 1, tmp) < 0) return -1;

    // Preserve top 4 reserved bits of existing entry, write only 28 value bits
    u32 existing = *(u32 *)(tmp + byte_offset);
    u32 updated  = (existing & 0xF0000000UL) | (value & FAT32_CLUSTER_MASK);
    *(u32 *)(tmp + byte_offset) = updated;

    if (drive->write((void*)drive, fat_sector, 1, tmp) < 0) return -1;

    // Mirror to FAT2 if present
    if (pvol->bpb.num_fats > 1) {
        u32 fat2_sector = fat_sector + pvol->sectors_per_fat;
        if (drive->write((void*)drive, fat2_sector, 1, tmp) < 0) return -1;
    }
    return 0;
}

static u32 fat32_alloc_cluster(struct kdrive *drive, FAT32_Volume *pvol)
{
    u32 fat_sectors      = pvol->sectors_per_fat;
    u32 entries_per_sector = drive->sector_size / 4;
    u8  tmp[512];
    // The last FAT sector can have entries past the end of the data region
    u32 max_cluster = (pvol->total_sectors - (pvol->data_lba - pvol->partition_lba)) /
                      pvol->bpb.sectors_per_cluster + 1;

    for (u32 s = 0; s < fat_sectors; s++) {
        if (drive->read((void*)drive, pvol->fat_lba + s, 1, tmp) < 0) return 0;
        for (u32 e = 0; e < entries_per_sector; e++) {
            u32 val     = *(u32 *)(tmp + e * 4) & FAT32_CLUSTER_MASK;
            u32 cluster = s * entries_per_sector + e;
            if (cluster < 2) continue;
            if (cluster > max_cluster) return 0; // disk full
            if (val == FAT32_CLUSTER_FREE) {
                // Mark as EOC, preserving top nibble
                u32 existing = *(u32 *)(tmp + e * 4);
                *(u32 *)(tmp + e * 4) =
                    (existing & 0xF0000000UL) | (FAT32_CLUSTER_EOC & FAT32_CLUSTER_MASK);
                if (drive->write((void*)drive, pvol->fat_lba + s, 1, tmp) < 0) return 0;
                // Mirror to FAT2
                if (pvol->bpb.num_fats > 1)
                    drive->write((void*)drive,
                                 pvol->fat_lba + pvol->sectors_per_fat + s, 1, tmp);
                return cluster;
            }
        }
    }
    return 0; // disk full
}

static void format_83_name(const u8 *raw_name, const u8 *raw_ext,
                            char *buf)
{
    int i = 0;
    for (int n = 0; n < 8; n++) {
        if (raw_name[n] == ' ') break;
        buf[i++] = raw_name[n];
    }
    int has_ext = 0;
    for (int n = 0; n < 3; n++) {
        if (raw_ext[n] != ' ') { has_ext = 1; break; }
    }
    if (has_ext) {
        buf[i++] = '.';
        for (int n = 0; n < 3; n++) {
            if (raw_ext[n] == ' ') break;
            buf[i++] = raw_ext[n];
        }
    }
    buf[i] = '\0';
}

static void encode_83_name(char *name, u8 *raw8, u8 *raw3)
{
    int i;
    for (i = 0; i < 8; i++) raw8[i] = ' ';
    for (i = 0; i < 3; i++) raw3[i] = ' ';

    int dot = -1;
    for (i = 0; name[i]; i++) if (name[i] == '.') dot = i;

    int base_len = (dot >= 0) ? dot : (int)strlen(name);
    if (base_len > 8) base_len = 8; // raw8 is only 8 bytes long
    for (i = 0; i < base_len; i++) {
        char c = name[i];
        if (c >= 'a' && c <= 'z') c -= 32;
        raw8[i] = (u8)c;
    }
    if (dot >= 0) {
        int ext_len = (int)strlen(name) - dot - 1;
        if (ext_len > 3) ext_len = 3;
        for (i = 0; i < ext_len; i++) {
            char c = name[dot + 1 + i];
            if (c >= 'a' && c <= 'z') c -= 32;
            raw3[i] = (u8)c;
        }
    }
}

typedef int (*dir_entry_cb)(FAT32_DirEntry *entry, u32 lba,
                             u32 entry_index_in_sector, void *ctx);

static void fat32_dir_iterate(struct kdrive *drive, FAT32_Volume *pvol,
                               u32 start_cluster,
                               u8 *buf,
                               dir_entry_cb cb, void *ctx)
{
    u32 cluster = start_cluster;
    u32 entries_per_sector = drive->sector_size / 32;

    while (cluster >= 2 && cluster < FAT32_CLUSTER_BAD) {
        u32 lba = cluster_to_lba(pvol, cluster);
        for (u32 s = 0; s < pvol->bpb.sectors_per_cluster; s++) {
            if (drive->read((void*)drive, lba + s, 1, buf) < 0) return;
            FAT32_DirEntry *entries = (FAT32_DirEntry *)buf;
            for (u32 e = 0; e < entries_per_sector; e++) {
                if (cb(&entries[e], lba + s, e, ctx))
                    return;
            }
        }
        cluster = fat32_next_cluster(drive, pvol, cluster);
    }
}

static u32 fat32_write_cluster_chain(struct kdrive *drive,
                                           FAT32_Volume *pvol,
                                           const u8 *content, size_t len)
{
    size_t cluster_size    = (size_t)pvol->bpb.bytes_per_sector *
                             pvol->bpb.sectors_per_cluster;
    size_t clusters_needed = (len == 0) ? 1
                             : (len + cluster_size - 1) / cluster_size;

    u32 first_cluster = 0;
    u32 prev_cluster  = 0;
    size_t   remaining     = len;

    for (size_t c = 0; c < clusters_needed; c++) {
        u32 cl = fat32_alloc_cluster(drive, pvol);
        if (cl == 0) return 0;

        if (first_cluster == 0) first_cluster = cl;
        if (prev_cluster  != 0) fat32_write_fat(drive, pvol, prev_cluster, cl);
        prev_cluster = cl;

        u32 lba = cluster_to_lba(pvol, cl);
        u8  tmp[512];

        for (u32 s = 0; s < pvol->bpb.sectors_per_cluster; s++) {
            memset(tmp, 0, drive->sector_size);
            size_t chunk = (remaining > drive->sector_size) ? drive->sector_size
                                                             : remaining;
            if (chunk > 0 && content) {
                size_t src_off = len - remaining;
                memcpy(tmp, content + src_off, chunk);
                remaining -= chunk;
            }
            drive->write((void*)drive, lba + s, 1, tmp);
        }
    }
    return first_cluster;
}

// free a cluster chain
static void fat32_free_cluster_chain(struct kdrive *drive, FAT32_Volume *pvol,
                                      u32 cluster)
{
    while (cluster >= 2 && cluster < FAT32_CLUSTER_BAD) {
        u32 next = fat32_next_cluster(drive, pvol, cluster);
        fat32_write_fat(drive, pvol, cluster, FAT32_CLUSTER_FREE);
        cluster = next;
    }
}

// Write a modified directory entry back to disk
static int fat32_write_dir_entry(struct kdrive *drive,
                                  u32 lba, u32 idx_in_sector,
                                  const FAT32_DirEntry *entry)
{
    u8 tmp[512];
    if (drive->read((void*)drive, lba, 1, tmp) < 0) return -1;
    FAT32_DirEntry *slot = (FAT32_DirEntry *)tmp + idx_in_sector;
    *slot = *entry;
    if (drive->write((void*)drive, lba, 1, tmp) < 0) return -1;
    return 0;
}

static u32 fat32_get_cluster(struct kdrive *drive, FAT32_Volume *pvol, u32 first_cluster, size_t index, bool allocate) {
    u32 cluster = first_cluster;

    for (size_t i = 0; i < index; i++) {
        u32 next = fat32_next_cluster(drive, pvol, cluster);

        if (!IS_CLUSTER_VALID(next)) {
            if (!allocate)
                return 0;

            next = fat32_alloc_cluster(drive, pvol);

            if (!IS_CLUSTER_VALID(next))
                return 0;

            fat32_write_fat(drive, pvol, cluster, next);
            fat32_write_fat(drive, pvol, next, FAT32_CLUSTER_EOC);
        }

        cluster = next;
    }

    return cluster;
}

size_t fat32_write_file(struct filesystem_file* file, size_t offset, const u8 *content, size_t len) {
    RO_MACRO(file->fs);

    struct kdrive *drive = file->fs->drive;
    FAT32_Volume *pvol = file->fs->userdata1;

    size_t sector_size = drive->sector_size;
    size_t cluster_size =
        (size_t)pvol->bpb.bytes_per_sector *
        pvol->bpb.sectors_per_cluster;

    if (len > ULONG_MAX - offset)
        return 0;

    u32 first_cluster = file->userdata2;

    if (first_cluster == 0) {
        first_cluster = fat32_alloc_cluster(drive, pvol);
        if (!first_cluster)
            return 0;

        file->userdata2 = first_cluster;
        fat32_write_fat(drive, pvol, first_cluster, FAT32_CLUSTER_EOC);
    }

    size_t written = 0;

    while (written < len) {
        size_t pos = offset + written;

        size_t cluster_index = pos / cluster_size;
        size_t cluster_offset = pos % cluster_size;

        u32 cluster = fat32_get_cluster(
            drive, pvol, first_cluster,
            cluster_index, true
        );

        if (!cluster)
            break;

        u32 sector_index = cluster_offset / sector_size;
        size_t byte_offset = cluster_offset % sector_size;

        size_t chunk = sector_size - byte_offset;

        if (chunk > len - written)
            chunk = len - written;

        u32 lba = cluster_to_lba(pvol, cluster) + sector_index;

        u8 tmp[512];

        if (byte_offset != 0 || chunk != sector_size) {
            drive->read((void *)drive, lba, 1, tmp);
        }

        memcpy(tmp + byte_offset, content + written, chunk);

        drive->write((void *)drive, lba, 1, tmp);

        written += chunk;
    }

    if (offset + written > file->file_size)
        file->file_size = offset + written;

    // Update the existing directory entry (keeping its name, attributes and creation date)
    u8 dir_sector[512];
    FAT32_DirEntry entry;
    if (drive->read((void*)drive, file->userdata3, 1, dir_sector) < 0)
        return written;
    entry = ((FAT32_DirEntry *)dir_sector)[file->userdata4];

    entry.attributes        |= FAT32_ATTR_ARCHIVE;
    entry.first_cluster_high = (u16)(first_cluster >> 16);
    entry.first_cluster_low  = (u16)(first_cluster & 0xFFFF);
    entry.file_size          = (u32)file->file_size;
    entry.write_date         = (u16)((44 << 9) | (1 << 5) | 1);

    fat32_write_dir_entry(drive, file->userdata3, file->userdata4, &entry);

    return written; // Callers (vfs) expect the number of bytes written
}

typedef struct {
    // In
    FAT32_DirEntry *entry_to_write; // NULL = just find; non-NULL = write & stop
    u8 target8[8];
    u8 target3[3];
    int find_free;    // 1 = looking for a free slot
    int find_match;   // 1 = looking for a name match

    int found;
    u32 found_lba;
    u32 found_idx; // index within found_lba sector
    FAT32_DirEntry result; // copy of the entry found (for read operations)
} DirSearchCtx;

static int dir_search_cb(FAT32_DirEntry *e, u32 lba,
                          u32 idx, void *ctx_raw)
{
    DirSearchCtx *ctx = (DirSearchCtx *)ctx_raw;
    u8 first = e->name[0];

    if (ctx->find_free) {
        if (first == FAT32_ENTRY_FREE || first == FAT32_ENTRY_END) {
            ctx->found     = 1;
            ctx->found_lba = lba;
            ctx->found_idx = idx;
            return 1; // stop
        }
        return 0;
    }

    if (ctx->find_match) {
        if (first == FAT32_ENTRY_END)  return 1; // stop – no more entries
        if (first == FAT32_ENTRY_FREE) return 0;
        if (e->attributes & FAT32_ATTR_VOLUME_ID) return 0;
        if ((e->attributes & FAT32_ATTR_LFN) == FAT32_ATTR_LFN) return 0;

        int match = 1;
        for (int k = 0; k < 8; k++)
            if (e->name[k] != ctx->target8[k]) { match = 0; break; }
        if (match)
            for (int k = 0; k < 3; k++)
                if (e->ext[k] != ctx->target3[k]) { match = 0; break; }

        if (match) {
            ctx->found     = 1;
            ctx->found_lba = lba;
            ctx->found_idx = idx;
            ctx->result    = *e;
            return 1; // stop
        }
    }
    return 0;
}

int fat32_create_file(struct filesystem *fs, u32 dir_cluster, char *name,
                       const u8 *content, size_t len)
{
    RO_MACRO(fs)

    FAT32_Volume   *pvol  = (FAT32_Volume *)fs->userdata1;
    struct kdrive *drive = fs->drive;

    // Find a free slot in root directory
    u8 tmp[512];
    DirSearchCtx ctx;
    memset(&ctx, 0, sizeof(ctx));
    ctx.find_free = 1;

    fat32_dir_iterate(drive, pvol, dir_cluster, tmp, dir_search_cb, &ctx);
    if (!ctx.found) return -1; // root directory full

    // Allocate cluster chain for content
    u32 first_cluster = fat32_write_cluster_chain(drive, pvol, content, len);
    if (first_cluster == 0 && len > 0) return -1;

    // Build directory entry
    FAT32_DirEntry entry;
    memset(&entry, 0, sizeof(entry));
    encode_83_name(name, entry.name, entry.ext);
    entry.attributes        = FAT32_ATTR_ARCHIVE;
    entry.first_cluster_high = (u16)(first_cluster >> 16);
    entry.first_cluster_low  = (u16)(first_cluster & 0xFFFF);
    entry.file_size          = (u32)len;
    entry.write_date         = (u16)((44 << 9) | (1 << 5) | 1);
    entry.write_time         = 0;
    entry.create_date        = entry.write_date;
    entry.create_time        = 0;

    return fat32_write_dir_entry(drive, ctx.found_lba, ctx.found_idx, &entry);
}

int fat32_delete_file(struct filesystem *fs, char *name)
{
    RO_MACRO(fs)

    FAT32_Volume   *pvol  = (FAT32_Volume *)fs->userdata1;
    struct kdrive *drive = fs->drive;

    u8 tmp[512];
    DirSearchCtx ctx;
    memset(&ctx, 0, sizeof(ctx));
    ctx.find_match = 1;
    encode_83_name(name, ctx.target8, ctx.target3);

    fat32_dir_iterate(drive, pvol, pvol->root_cluster, tmp, dir_search_cb, &ctx);
    if (!ctx.found) return -1;

    // Free cluster chain
    u32 cluster = ((u32)ctx.result.first_cluster_high << 16) |
                        ctx.result.first_cluster_low;
    fat32_free_cluster_chain(drive, pvol, cluster);

    // Mark entry as free
    FAT32_DirEntry del = ctx.result;
    del.name[0] = FAT32_ENTRY_FREE;
    return fat32_write_dir_entry(drive, ctx.found_lba, ctx.found_idx, &del);
}

//ember2819
int fat32_mkdir(struct filesystem *fs, u32 dir_cluster, const char *name)
{
    RO_MACRO(fs)

    FAT32_Volume   *pvol  = (FAT32_Volume *)fs->userdata1;
    struct kdrive *drive = fs->drive;

    u8 tmp[512];
    DirSearchCtx ctx;
    memset(&ctx, 0, sizeof(ctx));
    ctx.find_free = 1;

    fat32_dir_iterate(drive, pvol, dir_cluster, tmp, dir_search_cb, &ctx);
    if (!ctx.found) return -ENOSPC;

    FAT32_DirEntry entry;
    memset(&entry, 0, sizeof(entry));
    encode_83_name((char*)name, entry.name, entry.ext); // Limits the filename size to 8
    entry.attributes         = FAT32_ATTR_DIRECTORY;
    entry.write_date         = (u16)((44 << 9) | (1 << 5) | 1);
    entry.create_date        = entry.write_date;

    u32 cluster = fat32_alloc_cluster(drive, pvol);
    if (!cluster) return -ENOSPC;
    entry.first_cluster_low  = cluster & 0xFFFF;
    entry.first_cluster_high = cluster >> 16;

    // A new directory cluster must be zeroed (otherwise old data shows up as entries)
    // and start with the "." and ".." entries
    u8 dir_sector[512];
    u32 lba = cluster_to_lba(pvol, cluster);
    memset(dir_sector, 0, sizeof(dir_sector));
    for (u32 sec = 1; sec < pvol->bpb.sectors_per_cluster; sec++)
        drive->write((void*)drive, lba + sec, 1, dir_sector);

    FAT32_DirEntry *dot = (FAT32_DirEntry *)dir_sector;
    memset(dot[0].name, ' ', 8); memset(dot[0].ext, ' ', 3);
    dot[0].name[0]            = '.';
    dot[0].attributes         = FAT32_ATTR_DIRECTORY;
    dot[0].first_cluster_low  = entry.first_cluster_low;
    dot[0].first_cluster_high = entry.first_cluster_high;
    dot[0].write_date         = entry.write_date;

    u32 parent = (dir_cluster == pvol->root_cluster) ? 0 : dir_cluster; // ".." of a root child is 0
    memset(dot[1].name, ' ', 8); memset(dot[1].ext, ' ', 3);
    dot[1].name[0]            = '.';
    dot[1].name[1]            = '.';
    dot[1].attributes         = FAT32_ATTR_DIRECTORY;
    dot[1].first_cluster_low  = parent & 0xFFFF;
    dot[1].first_cluster_high = parent >> 16;
    dot[1].write_date         = entry.write_date;

    if (drive->write((void*)drive, lba, 1, dir_sector) < 0) return -EIO;

    return fat32_write_dir_entry(drive, ctx.found_lba, ctx.found_idx, &entry);
}

void fat32_print_info(struct filesystem *fs, u8 color)
{
    FAT32_Volume *v = (FAT32_Volume *)fs->userdata1;

    printc("-- FAT32 Volume Info --\n", color);
    printf("  Bytes/sector:      %d\n", v->bpb.bytes_per_sector);
    printf("  Sectors/cluster:   %d\n", v->bpb.sectors_per_cluster);
    printf("  Reserved sectors:  %d\n", v->bpb.reserved_sectors);
    printf("  FATs:              %d\n", v->bpb.num_fats);
    printf("  Sectors/FAT:       %d\n", v->sectors_per_fat);
    printf("  Root cluster:      %d\n", v->root_cluster);
    printf("  Total sectors:     %d\n", v->total_sectors);
    printf("  FAT LBA:           %d\n", v->fat_lba);
    printf("  Data area LBA:     %d\n", v->data_lba);
    printc("-----------------------\n", color);
}

typedef struct {
    FAT32_Volume   *pvol;
    struct filesystem *fs;
    size_t count;
    filesystem_entry *entries;
    size_t idx;
    int counting; // 1 = first pass (count), 0 = second pass (fill)
} EnumCtx;

static int enum_count_cb(FAT32_DirEntry *e, u32 lba,
                          u32 idx, void *ctx_raw)
{
    (void)lba; (void)idx;
    EnumCtx *ctx = (EnumCtx *)ctx_raw;
    u8 first = e->name[0];
    if (first == FAT32_ENTRY_END) return 1;
    if (first == FAT32_ENTRY_FREE) return 0;
    if (e->attributes & FAT32_ATTR_VOLUME_ID) return 0;
    if ((e->attributes & FAT32_ATTR_LFN) == FAT32_ATTR_LFN) return 0;
    ctx->count++;
    return 0;
}

static struct filesystem_entries fat32_fs_get_dir_entries(struct filesystem_dir* dir) { return fat32_get_dir_entries(dir->fs, dir->userdata2); }

static int enum_fill_cb(FAT32_DirEntry *e, u32 lba,
                         u32 idx_in_sec, void *ctx_raw)
{
    (void)lba; (void)idx_in_sec;
    EnumCtx *ctx = (EnumCtx *)ctx_raw;
    u8 first = e->name[0];
    if (first == FAT32_ENTRY_END) return 1;
    if (first == FAT32_ENTRY_FREE) return 0;
    if (e->attributes & FAT32_ATTR_VOLUME_ID) return 0;
    if ((e->attributes & FAT32_ATTR_LFN) == FAT32_ATTR_LFN) return 0;

    if (ctx->idx >= ctx->count) return 1; // The directory changed between both passes
    filesystem_entry *entry = &ctx->entries[ctx->idx];
    u32 cluster = ((u32)e->first_cluster_high << 16) | e->first_cluster_low;

    if (e->attributes & FAT32_ATTR_DIRECTORY) {
        entry->type     = ENTRY_DIRECTORY;
        entry->dir.fs   = ctx->fs;
        entry->dir.userdata2 = cluster;
        entry->dir.get_entries = fat32_fs_get_dir_entries;
        entry->dir.userdata1   = ctx->pvol;
        // Use the dir fields: file.userdata4 overlaps (and clobbered) dir.get_entries
        entry->dir.userdata3   = lba;
        entry->dir.userdata4   = idx_in_sec;
        format_83_name(e->name, e->ext, entry->dir.name);
    } else {
        entry->type            = ENTRY_FILE;
        entry->file.fs         = ctx->fs;
        entry->file.file_size  = e->file_size;
        entry->file.userdata1  = ctx->pvol;
        entry->file.userdata2  = (size_t)cluster;
        entry->file.userdata3  = lba;
        entry->file.userdata4  = idx_in_sec;
        format_83_name(e->name, e->ext, entry->file.name);
    }
    ctx->idx++;
    return 0;
}

struct filesystem_entries fat32_get_dir_entries(struct filesystem *fs, u32 dir_cluster)
{
    FAT32_Volume *pvol = (FAT32_Volume *)fs->userdata1;
    struct filesystem_entries result;
    result.count   = 0;
    result.entries = 0;

    u8 tmp[512];
    EnumCtx ctx;
    memset(&ctx, 0, sizeof(ctx));
    ctx.pvol     = pvol;
    ctx.fs       = fs;
    ctx.counting = 1;

    fat32_dir_iterate(fs->drive, pvol, dir_cluster, tmp,
                      enum_count_cb, &ctx);

    if (ctx.count == 0) return result;

    ctx.entries  = kmalloc(ctx.count * sizeof(filesystem_entry));
    if (!ctx.entries) return result;
    memset(ctx.entries, 0, ctx.count * sizeof(filesystem_entry));
    ctx.idx      = 0;
    ctx.counting = 0;

    fat32_dir_iterate(fs->drive, pvol, dir_cluster, tmp,
                      enum_fill_cb, &ctx);

    result.count   = ctx.idx; // What was actually filled
    result.entries = ctx.entries;
    return result;
}

static struct filesystem_entries fat32_get_root_entries(struct filesystem *fs)
{
    return fat32_get_dir_entries(fs, fs->root_dir.userdata2);
}

struct filesystem *fat32_drive_open(struct kdrive *drive,
                                     struct partition *partition)
{
    FAT32_Volume volume;
    memset(&volume, 0, sizeof(FAT32_Volume));
    volume.partition_lba = partition->lba;
    volume.drive         = drive;

    if (drive->read((void*)drive, partition->lba, 1, sector_buf) < 0)
        return NULL;
    memcpy(&volume.bpb, sector_buf, sizeof(FAT32_BPB));

    if (volume.bpb.bytes_per_sector != drive->sector_size || volume.bpb.bytes_per_sector > 512 ||
        volume.bpb.sectors_per_cluster == 0 || volume.bpb.num_fats == 0 || volume.bpb.root_cluster < 2) {
        printf("FAT32] Error: invalid BPB (zero bytes/sector or sectors/cluster)\n");
        goto error;
    }

    if (volume.bpb.bytes_per_sector != drive->sector_size)
        printf("FAT32] Warn: FAT32 BPB sector size is not equal to the disk sector size\n");

    if (volume.bpb.sectors_per_fat_16 != 0) {
        printf("FAT32] Error: sectors_per_fat_16 != 0; this may be a FAT16 volume\n");
        goto error;
    }

    volume.sectors_per_fat = volume.bpb.sectors_per_fat_32;
    volume.fat_lba         = partition->lba + volume.bpb.reserved_sectors;
    volume.data_lba        = volume.fat_lba +
                             ((u32)volume.bpb.num_fats * volume.sectors_per_fat);
    volume.root_cluster    = volume.bpb.root_cluster;
    volume.total_sectors   = volume.bpb.total_sectors_32; // always non-zero for FAT32
    volume.mounted         = 1;

    struct filesystem *filesystem = kmalloc(sizeof(struct filesystem));
    FAT32_Volume      *pvolume    = kmalloc(sizeof(FAT32_Volume));
    if (!filesystem || !pvolume) {
        kfree(filesystem);
        kfree(pvolume);
        goto error;
    }
    memset(filesystem, 0, sizeof(struct filesystem));
    memcpy(pvolume, &volume, sizeof(FAT32_Volume));

    filesystem->drive       = drive;
    filesystem->partition   = partition;
    filesystem->userdata1   = pvolume;

    filesystem->root_dir.name[0] = '/';
    filesystem->root_dir.name[1] = 0;
    filesystem->root_dir.userdata2 = pvolume->root_cluster;
    filesystem->root_dir.type = ENTRY_DIRECTORY;
    filesystem->root_dir.fs = filesystem;
    filesystem->root_dir.get_entries = fat32_fs_get_dir_entries;

    return filesystem;

error:
    if (partition->sysname) printf("Failed to make the FAT32 Filesystem from the partition %s\n", partition->sysname);

    return NULL;
}

struct filesystem *fat32_drive_close(struct filesystem *fs)
{
    // fs->drive belongs to the drives list, not to this filesystem
    kfree(fs->userdata1);
    fs->userdata1 = NULL;

    return fs;
}

size_t fat32_file_read(struct filesystem_file* file, u32 offset, size_t len, u8 *buf)
{
    FAT32_Volume *pvol   = (FAT32_Volume *)file->userdata1;
    size_t cluster_size  = (size_t)pvol->bpb.bytes_per_sector *
                           pvol->bpb.sectors_per_cluster;
    u32 current_cluster = (u32)file->userdata2;

    // Don't read past the end of the file (the rest of the cluster is garbage)
    if (offset >= file->file_size) return 0;
    if (len > file->file_size - offset) len = file->file_size - offset;

    // Skip clusters to reach the requested offset
    u32 clusters_to_skip = (u32)(offset / cluster_size);
    size_t   cluster_offset   = offset % cluster_size;
    for (u32 i = 0; i < clusters_to_skip; i++) {
        current_cluster = fat32_next_cluster(file->fs->drive, pvol, current_cluster);
        if (current_cluster >= FAT32_CLUSTER_BAD) return 0;
    }

    size_t bytes_read = 0;

    while (bytes_read < len) {
        if (current_cluster < 2 || current_cluster >= FAT32_CLUSTER_BAD) break;

        u32 lba              = cluster_to_lba(pvol, current_cluster);
        size_t   offset_in_cluster = cluster_offset;
        i32  bytes_in_cluster  = (i32)(cluster_size - cluster_offset);
        u32 to_copy = (u32)(len - bytes_read);
        if ((i32)to_copy > bytes_in_cluster)
            to_copy = (u32)bytes_in_cluster;

        while (to_copy > 0) {
            u32 sector_index  = (u32)(offset_in_cluster / file->fs->drive->sector_size);
            u32 offset_in_sec = (u32)(offset_in_cluster % file->fs->drive->sector_size);
            u32 avail         = file->fs->drive->sector_size - offset_in_sec;
            u32 chunk         = to_copy < avail ? to_copy : avail;

            if (file->fs->drive->read(file->fs->drive, lba + sector_index, 1, sector_buf) < 0)
                return bytes_read > 0 ? bytes_read : (size_t)-1;

            memcpy(buf + bytes_read, sector_buf + offset_in_sec, chunk);
            bytes_read        += chunk;
            offset_in_cluster += chunk;
            to_copy           -= chunk;
        }

        cluster_offset = offset_in_cluster;
        if (cluster_offset >= cluster_size) {
            cluster_offset  = 0;
            current_cluster = fat32_next_cluster(file->fs->drive, pvol, current_cluster);
        }
    }
    return bytes_read;
}
