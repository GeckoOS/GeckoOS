#include <fs/vfs.h>
#include <fs/types/fat32_vfs.h>
#include <fs/types/devfs.h>
#include <fs/fs.h>
#include <mem/mmu.h>
#include <sys/std.h>
#include <sys/types.h>
#include <terminal/printf.h>
#include <sys/errno.h>
#include <terminal/terminal.h>

/*
    Before you start using a new filesystem, you have
    to initialize its vfs filesystem ops: vfs_fat32_init, vfs_devfs_init
*/

struct vfs_inode_ops* vfs_ops[4]; // 1 = FAT32, 3 = devfs

struct vfs_filesystem* root_vfs;
static struct vfs_inode* vfs_cache;

char tmp[PATH_MAX];

struct vfs_filesystem* vfs_get_root()
    { return root_vfs; }

int vfs_fat32_init() {
    if (vfs_ops[FS_TYPE_FAT32]) return 0;

    struct vfs_inode_ops* ops = (vfs_ops[FS_TYPE_FAT32] = kmalloc(sizeof(struct vfs_inode_ops)));
    if (!ops) return -ENOMEM;

    ops->read = fat32_vfs_read_file;
    ops->lookup = fat32_vfs_lookup;
    ops->write = fat32_vfs_write_file;
    ops->mkdir = fat32_vfs_mkdir;
    ops->create = fat32_vfs_create;
    ops->opendir = fat32_vfs_opendir;

    return 0;
}
int vfs_devfs_init() {
    if (vfs_ops[FS_TYPE_DEVFS]) return 0;

    struct vfs_inode_ops* ops = (vfs_ops[FS_TYPE_DEVFS] = kmalloc(sizeof(struct vfs_inode_ops)));
    if (!ops) return -ENOMEM;
    memset(ops, 0, sizeof(struct vfs_inode_ops)); // Unset operations must be NULL, not garbage

    ops->read = devfs_vfs_read;
    ops->lookup = devfs_vfs_lookup;
    ops->write = devfs_vfs_write;
    ops->mkdir = devfs_vfs_mkdir;
    ops->create = devfs_vfs_create;

    return 0;
}

struct vfs_inode* vfs_inode_find(struct vfs_filesystem* fs, u64 ino) {
    struct vfs_inode* curl = vfs_cache;

    while (curl) {
        if (curl->fs == fs && curl->ino == ino) return curl;

        curl = curl->next;
    }

    return NULL;
}
struct vfs_inode* vfs_inode_create(struct vfs_filesystem* fs, u64 ino) {
    if (!fs) return NULL;

    struct vfs_inode* inode;
    if ((inode = vfs_inode_find(fs, ino)))
        return inode;

    inode = kmalloc(sizeof(struct vfs_inode));
    if (!inode) return NULL;

    memset(inode, 0, sizeof(struct vfs_inode));

    inode->fs = fs;
    inode->ino = ino;

    inode->next = vfs_cache;
    vfs_cache = inode;

    return inode;
}
int vfs_fs_create_vfs(struct filesystem* fs) {
    struct vfs_filesystem* filesystem = kmalloc(sizeof(struct vfs_filesystem));
    // TODO: Mem checker
    memcpy(filesystem->name, fs->volume_name, sizeof(fs->volume_name));
    fs->vfs = filesystem;

    filesystem->root = kmalloc(sizeof(struct vfs_inode));
    if (!filesystem->root) {
        kfree(filesystem);
        return -ENOMEM;
    }
    memset(filesystem->root, 0, sizeof(struct vfs_inode));

    filesystem->root->fs = filesystem;
    filesystem->root->mode = VFS_DIR;
    if (!fs->fs_type) {
        #ifdef DEBUG
            dprintf("tried to create a vfs with a filesystem with no driver\n");
        #endif
        return -1;
    }
    filesystem->root->ops = vfs_ops[fs->fs_type];
    filesystem->root->ino = fs->root_dir.userdata2;
    filesystem->fs_father = fs;

    return 0;
}

void vfs_set_leader(struct vfs_filesystem* vfs)
    { root_vfs = vfs; }

int vfs_lookup(struct vfs_inode* inode, const char* name, struct vfs_inode** buffer) {
    if (!inode || !inode->ops || !inode->ops->lookup) return -ENOENT;
    return inode->ops->lookup(inode, name, buffer);
}

int vfs_lookup_path(const char* path, struct vfs_inode** buffer) {
    if (!path || !root_vfs) return -EINVAL;

    char tmp[PATH_MAX];
    char* saveptr = NULL;
    strncpy(tmp, path, PATH_MAX - 1);
    tmp[PATH_MAX - 1] = 0;

    char* tok = strtok_r(tmp, "/", &saveptr);

    struct vfs_inode* search_in = root_vfs->root;
    if (!search_in) return -EINVAL;

    while (tok) {
        struct vfs_inode* found = NULL;
        if (search_in->mount)
            search_in = search_in->mount->root;
        if (vfs_lookup(search_in, tok, &found) != 0)
            return -ENOENT;
        search_in = found;

        tok = strtok_r(NULL, "/", &saveptr);
    }
    *buffer = search_in;

    return 0;
}

size_t vfs_read(struct vfs_inode* inode, u8* buffer, size_t count, size_t offset)
    { return inode->mode != VFS_DIR ? inode->ops->read(inode, offset, buffer, count) : -EISDIR; }
size_t vfs_read_path(const char* path, u8* buffer, size_t count, size_t offset) {
    struct vfs_inode* inode;
    if (0 != vfs_lookup_path(path, &inode)) return -ENOENT;
    if (VFS_DIR == inode->mode) return -EISDIR;

    return inode->ops->read(inode, offset, buffer, count);
}

size_t vfs_write(struct vfs_inode* inode, const u8* buffer, size_t count, size_t offset)
    { return inode->mode != VFS_DIR ? inode->ops->write(inode, offset, buffer, count) : -EISDIR; }
size_t vfs_write_path(const char* path, const u8* buffer, size_t count, size_t offset) {
    struct vfs_inode* inode;
    if (0 != vfs_lookup_path(path, &inode)) return -ENOENT;
    if (VFS_DIR == inode->mode) return -EISDIR;

    return inode->ops->write(inode, offset, buffer, count);
}

int vfs_mount(const char* name, struct vfs_filesystem* vfs) {
    if (!vfs) return -EINVAL;

    struct vfs_inode* inode;
    if (vfs_lookup_path(name, &inode) != 0) return -ENOENT;

    if (!inode->mount) {
        inode->mount = kmalloc(sizeof(struct mount));
        if (!inode->mount) return -ENOMEM;
    }
    inode->mount->fs = vfs;
    inode->mount->mountpoint = inode;
    inode->mount->root = vfs->root;

    return 0;
}

int vfs_umount(const char* name) {
    struct vfs_inode* inode;
    if (vfs_lookup_path(name, &inode) != 0) return -ENOENT;

    if (inode->mount) kfree(inode->mount);
    inode->mount = NULL;

    return 0;
}

int vfs_mkdir(struct vfs_inode* inode, const char* name) {
    if (!inode || !inode->ops || !inode->ops->mkdir) return -EINVAL;
    return inode->ops->mkdir(inode, name);
}

/*
    Walks every component of path but the last one (which must not exist) and
    returns its parent directory and its name
*/
static int vfs_resolve_parent(char* tmp, struct vfs_inode** parent, char** name) {
    char* saveptr = NULL;
    char* tok = strtok_r(tmp, "/", &saveptr);

    if (!root_vfs) return -EINVAL;
    struct vfs_inode* search_in = root_vfs->root;
    if (!search_in || !tok) return -EINVAL;

    while (tok) {
        char* next = strtok_r(NULL, "/", &saveptr);
        struct vfs_inode* found = NULL;

        if (search_in->mount)
            search_in = search_in->mount->root;

        if (vfs_lookup(search_in, tok, &found) != 0) {
            if (next) return -ENOENT; // A directory in the middle of the path doesn't exist
            *parent = search_in;
            *name = tok;
            return 0;
        }
        if (!next) return -EEXIST;
        if (found->mode != VFS_DIR) return -ENOTDIR;

        search_in = found;
        tok = next;
    }

    return -EINVAL;
}

int vfs_mkdir_path(const char* path) {
    if (!path) return -EINVAL;

    char tmp[PATH_MAX];
    struct vfs_inode* parent;
    char* name;
    int ret;

    strncpy(tmp, path, PATH_MAX - 1);
    tmp[PATH_MAX - 1] = 0;

    if ((ret = vfs_resolve_parent(tmp, &parent, &name)) != 0)
        return ret;

    return vfs_mkdir(parent, name);
}

int vfs_delete(struct vfs_inode* inode) {
    if (!inode || !inode->ops || !inode->ops->delete) return -EINVAL;

    return inode->ops->delete(inode);
}

struct vfs_file* vfs_open_path(const char* path, u32 flags) {
    struct vfs_file* file;
    struct vfs_inode* inode;

    if (0 != vfs_lookup_path(path, &inode)) return NULL;
    if (VFS_DIR == inode->mode) return NULL;

    file = kmalloc(sizeof(struct vfs_file));
    if (!file) goto err;
    memset(file, 0, sizeof(struct vfs_file));

    file->inode = inode;
    file->flags = flags;

    return file;
err:
#ifdef DEBUG
    dprintf("memory allocator failed (no mem available)\n");
#endif

    return NULL;
}

struct vfs_file* vfs_open(struct vfs_inode* inode, u32 flags) {
    struct vfs_file* file;

    if (VFS_DIR == inode->mode) return NULL;

    file = kmalloc(sizeof(struct vfs_file));
    if (!file) goto file_kmalloc_err;
    memset(file, 0, sizeof(struct vfs_file));

    file->inode = inode;
    file->flags = flags;

    return file;

file_kmalloc_err:
    pretty_printf("var file: no memory available")

    return NULL;
}

int vfs_read_file(struct vfs_file* file, u8* buffer, size_t count) {
    if (!(file->flags & P_FILE_R)) return -EBADF;

    int ret = vfs_read(file->inode, buffer, count, file->offset);
    if (ret > 0) file->offset += ret; // Only advance by what was actually read

    return ret;
}
int vfs_write_file(struct vfs_file* file, const u8* buffer, size_t count) {
    if (!(file->flags & P_FILE_W)) return -EBADF;

    int ret = vfs_write(file->inode, buffer, count, file->offset);
    if (ret > 0) file->offset += ret;

    return ret;
}

void vfs_close(struct vfs_file* file)
    { kfree(file); }

int vfs_create(struct vfs_inode* inode, const char* name) {
    if (!inode || !inode->ops || !inode->ops->create) return -EINVAL;
    return inode->ops->create(inode, name);
}

int vfs_create_path(const char* path) {
    if (!path) return -EINVAL;

    char tmp[PATH_MAX];
    struct vfs_inode* parent;
    char* name;
    int ret;

    strncpy(tmp, path, PATH_MAX - 1);
    tmp[PATH_MAX - 1] = 0;

    if ((ret = vfs_resolve_parent(tmp, &parent, &name)) != 0)
        return ret;

    return vfs_create(parent, name);
}

struct vfs_dir* vfs_opendir(struct vfs_inode* inode) {
    if (!inode) return NULL;
    if (inode->mount) inode = inode->mount->root;
    if (inode->mode != VFS_DIR || !inode->ops || !inode->ops->opendir) return NULL;
    return inode->ops->opendir(inode);
}

struct vfs_dir* vfs_opendir_path(const char* path) {
    struct vfs_inode* inode;
    if (vfs_lookup_path(path, &inode) != 0)
        return NULL;

    return vfs_opendir(inode);
}
