// Host-only libext2fs reader. The volume has no file descriptor or write callback.
// The caller supplies a checked, bounded source for each factory volume.
#include <stdint.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ext2fs/ext2fs.h>

typedef int (*read_fn)(uint64_t, unsigned, void *);
typedef int (*visit_fn)(const char *, const void *, unsigned);
static struct struct_io_manager manager;
static struct struct_io_channel channel;
static read_fn fetch;
static uint64_t length;

static errcode_t open_channel(const char *name, int flags, io_channel *out)
{
    if (!fetch || (flags & IO_FLAG_RW) || strcmp(name, "factory"))
        return EINVAL;
    channel = (struct struct_io_channel) {
        .magic = EXT2_ET_MAGIC_IO_CHANNEL, .manager = &manager,
        .name = "factory", .block_size = 1024, .refcount = 1,
    };
    *out = &channel;
    return 0;
}

static errcode_t close_channel(io_channel c) { return c == &channel ? 0 : EINVAL; }

static errcode_t set_block(io_channel c, int block)
{
    if (c != &channel || (block != 1024 && block != 2048 && block != 4096))
        return EINVAL;
    c->block_size = block;
    return 0;
}

static errcode_t read_blocks(io_channel c, unsigned long long block, int count, void *dest)
{
    if (!fetch || c != &channel || !dest || !count || count < -65536 || count > 16 ||
        block > length / c->block_size)
        return EINVAL;
    const unsigned bytes = count < 0 ? -count : count * c->block_size;
    const uint64_t offset = block * c->block_size;
    if (bytes > length - offset)
        return EINVAL;
    return fetch(offset, bytes, dest) == 1 ? 0 : EIO;
}

static errcode_t read_small(io_channel c, unsigned long block, int count, void *dest)
{
    return read_blocks(c, block, count, dest);
}

static struct struct_io_manager manager = {
    .magic = EXT2_ET_MAGIC_IO_MANAGER, .name = "factory-read",
    .open = open_channel, .close = close_channel, .set_blksize = set_block,
    .read_blk = read_small, .read_blk64 = read_blocks, .flush = close_channel,
};

struct walk {
    ext2_filsys fs;
    visit_fn visit;
    const char *path;
    int error;
};

static int entry(ext2_ino_t parent, int type, struct ext2_dir_entry *de,
                 int offset, int block, char *buf, void *arg)
{
    (void)parent;
    (void)offset;
    (void)block;
    (void)buf;
    struct walk *w = arg;
    if (type != DIRENT_OTHER_FILE || !de->inode)
        return 0;
    const int size = ext2fs_dirent_name_len(de);
    char path[320];
    if (size <= 0 || size > EXT2_NAME_LEN || memchr(de->name, 0, size) ||
        memchr(de->name, '/', size) ||
        snprintf(path, sizeof(path), "%s/%.*s", w->path, size, de->name) >= (int)sizeof(path))
        goto fail;
    // First pass sees only a directory item. Skip everything except explicit selections.
    int select = w->visit(path, NULL, 0);
    if (select == 0)
        return 0;
    if (select != 1)
        goto fail;
    struct ext2_inode inode;
    if (ext2fs_read_inode(w->fs, de->inode, &inode))
        goto fail;
    if (!LINUX_S_ISREG(inode.i_mode) || (inode.i_flags & EXT4_ENCRYPT_FL) ||
        !inode.i_links_count || !EXT2_I_SIZE(&inode) || EXT2_I_SIZE(&inode) > (1U << 20)) {
        if (w->visit(path, NULL, 1) != 0)
            goto fail;
        return 0;
    }
    const unsigned n = EXT2_I_SIZE(&inode);
    ext2_file_t file = NULL;
    unsigned char *data = malloc(n);
    unsigned got = 0;
    int ok = data && !ext2fs_file_open(w->fs, de->inode, 0, &file) &&
             !ext2fs_file_read(file, data, n, &got) && got == n;
    if (file && ext2fs_file_close(file))
        ok = 0;
    if (ok)
        ok = w->visit(path, data, n) == 0;
    free(data);
    if (ok)
        return 0;
fail:
    w->error = 1;
    return DIRENT_ABORT;
}

// Only descend through the enumerated directories. Never follow a symlink.
static int directory(struct walk *w, const char *path)
{
    char components[64];
    if (strlen(path) >= sizeof(components))
        return -1;
    strcpy(components, path);
    ext2_ino_t parent = EXT2_ROOT_INO;
    char *save = NULL;
    for (char *part = strtok_r(components, "/", &save); part; part = strtok_r(NULL, "/", &save)) {
        ext2_ino_t next;
        errcode_t rc = ext2fs_lookup(w->fs, parent, part, strlen(part), NULL, &next);
        if (rc == EXT2_ET_FILE_NOT_FOUND)
            return 0;
        struct ext2_inode ino;
        if (rc || ext2fs_read_inode(w->fs, next, &ino))
            return -1;
        if (!LINUX_S_ISDIR(ino.i_mode) || (ino.i_flags & EXT4_ENCRYPT_FL))
            return 0;
        parent = next;
    }
    w->path = path;
    return ext2fs_dir_iterate2(w->fs, parent, 0, NULL, entry, w) || w->error ? -1 : 0;
}

int factory_read(read_fn read, visit_fn visit, uint64_t volume_size)
{
    static const char *const paths[] = {
#if defined(T733_AUDIO_ROUTES)
        "etc",
#elif defined(T733_SENSOR_PROTOCOL)
        "etc/sensors", "etc/sensors/proto", "etc/init",
#elif defined(T733_SENSOR_STARTUP)
        "etc/sensors", "etc/sensors/proto", "etc/init", "bin", "bin/hw", "lib64", "lib",
#elif defined(T733_QTI_TRANSPORT)
        "lib64/hw", "lib/hw", "bin/hw",
#else
        "etc", "etc/audio", "etc/init", "etc/bluetooth", "etc/vintf/manifest",
        "lib64/hw", "lib/hw", "lib/modules", "firmware", "firmware/bluetooth",
        "firmware/qca", "bin/hw", "lib64", "lib",
#endif
    };
    if (fetch || !read || !visit || (volume_size != 1434193920 && volume_size != 4349952))
        return -1;
    struct walk w = { .visit = visit };
    length = volume_size;
    fetch = read;
    int result = -2;
    if (ext2fs_open("factory", EXT2_FLAG_64BITS, 0, 0, &manager, &w.fs))
        goto done;
    result = -3;
    if (w.fs->super->s_state != EXT2_VALID_FS ||
        ext2fs_has_feature_journal_needs_recovery(w.fs->super) ||
        !w.fs->blocksize || ext2fs_blocks_count(w.fs->super) > length / w.fs->blocksize)
        goto done;
    for (size_t i = 0; i < sizeof(paths) / sizeof(paths[0]); ++i) {
        result = -10 - (int)i;
        if (directory(&w, paths[i]))
            goto done;
    }
    result = 0;
done:
    if (w.fs)
        ext2fs_free(w.fs);
    fetch = NULL;
    length = 0;
    return result;
}
