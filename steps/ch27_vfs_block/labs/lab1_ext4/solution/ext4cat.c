// SPDX-License-Identifier: GPL-2.0
/*
 * ext4cat: reads files out of an ext4 image without mounting it.
 *
 *	ext4cat IMAGE info		superblock and group descriptors
 *	ext4cat IMAGE stat INO		one inode
 *	ext4cat IMAGE cat INO|/path	contents of a file
 *	ext4cat IMAGE ls INO|/path	entries of a directory
 */
#define _FILE_OFFSET_BITS 64
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "ext4fmt.h"

struct fs {
	int fd;
	uint32_t block_size;
	uint32_t inode_size;
	uint32_t desc_size;
	uint32_t groups;
	struct ext4_super sb;
};

static void die(const char *fmt, ...)
{
	va_list ap;

	va_start(ap, fmt);
	fprintf(stderr, "ext4cat: ");
	vfprintf(stderr, fmt, ap);
	fprintf(stderr, "\n");
	va_end(ap);
	exit(1);
}

/* Read exactly len bytes at byte offset off of the image. */
static void disk_read(const struct fs *fs, void *buf, size_t len, uint64_t off)
{
	ssize_t n = pread(fs->fd, buf, len, off);

	if (n < 0 || (size_t)n != len)
		die("cannot read %zu bytes at offset %llu", len,
		    (unsigned long long)off);
}

static void read_block(const struct fs *fs, void *buf, uint64_t block)
{
	disk_read(fs, buf, fs->block_size, block * fs->block_size);
}

static void open_fs(struct fs *fs, const char *image)
{
	struct ext4_super *sb = &fs->sb;
	uint32_t data_blocks;

	fs->fd = open(image, O_RDONLY);
	if (fs->fd < 0)
		die("cannot open %s", image);

	disk_read(fs, sb, sizeof(*sb), EXT4_SB_OFFSET);
	if (sb->s_magic != EXT4_MAGIC)
		die("bad magic 0x%x: not ext2/3/4", sb->s_magic);
	if (sb->s_feature_incompat & INCOMPAT_INLINE_DATA)
		die("inline_data is not supported");

	fs->block_size = 1024u << sb->s_log_block_size;
	fs->inode_size = sb->s_inode_size;
	fs->desc_size = 32;
	if (sb->s_feature_incompat & INCOMPAT_64BIT)
		fs->desc_size = sb->s_desc_size;
	/* block numbers below s_first_data_block belong to no group */
	data_blocks = sb->s_blocks_count_lo - sb->s_first_data_block;
	fs->groups = (data_blocks + sb->s_blocks_per_group - 1) /
		     sb->s_blocks_per_group;
}

/* The block where the inode table of one group starts. */
static uint64_t inode_table(const struct fs *fs, uint32_t group)
{
	struct ext4_group_desc gd = { 0 };
	/* the descriptor table is in the block after the superblock */
	uint64_t gdt = (uint64_t)(fs->sb.s_first_data_block + 1) * fs->block_size;
	size_t len = fs->desc_size < sizeof(gd) ? fs->desc_size : sizeof(gd);
	uint64_t block;

	disk_read(fs, &gd, len, gdt + (uint64_t)group * fs->desc_size);
	block = gd.bg_inode_table_lo;
	if (fs->desc_size > 32)
		block |= (uint64_t)gd.bg_inode_table_hi << 32;
	return block;
}

static void read_inode(const struct fs *fs, uint32_t ino, struct ext4_inode *inode)
{
	uint32_t group, index;
	uint64_t off;

	if (ino < 1 || ino > fs->sb.s_inodes_count)
		die("no inode %u", ino);
	/* inode numbers start at 1 */
	group = (ino - 1) / fs->sb.s_inodes_per_group;
	index = (ino - 1) % fs->sb.s_inodes_per_group;
	off = inode_table(fs, group) * fs->block_size +
	      (uint64_t)index * fs->inode_size;
	disk_read(fs, inode, sizeof(*inode), off);
}

static uint64_t inode_size(const struct ext4_inode *inode)
{
	return inode->i_size_lo | (uint64_t)inode->i_size_high << 32;
}

/*
 * Walk one node of the extent tree and copy what it maps into data,
 * which holds size bytes and starts out as zeros (so holes stay zero).
 */
static void walk_node(const struct fs *fs, const void *node, uint8_t *data,
		      uint64_t size)
{
	const struct ext4_extent_header *eh = node;
	const struct ext4_extent_idx *idx = (const void *)(eh + 1);
	const struct ext4_extent *ex = (const void *)(eh + 1);
	uint8_t *child;
	int i;

	if (eh->eh_magic != EXT4_EXT_MAGIC)
		die("bad extent node");

	if (eh->eh_depth) {
		child = malloc(fs->block_size);
		if (!child)
			die("out of memory");
		for (i = 0; i < eh->eh_entries; i++) {
			read_block(fs, child,
				   idx[i].ei_leaf_lo |
				   (uint64_t)idx[i].ei_leaf_hi << 32);
			walk_node(fs, child, data, size);
		}
		free(child);
		return;
	}

	for (i = 0; i < eh->eh_entries; i++) {
		uint64_t start = ex[i].ee_start_lo |
				 (uint64_t)ex[i].ee_start_hi << 32;
		uint64_t pos = (uint64_t)ex[i].ee_block * fs->block_size;
		uint64_t len = (uint64_t)ex[i].ee_len * fs->block_size;

		if (ex[i].ee_len > EXT4_UNWRITTEN)
			continue;	/* reads as zeros, like a hole */
		if (pos >= size)
			continue;
		if (len > size - pos)
			len = size - pos;
		disk_read(fs, data + pos, len, start * fs->block_size);
	}
}

/* The whole file in memory. Good enough for the small files of this lab. */
static uint8_t *read_file(const struct fs *fs, const struct ext4_inode *inode,
			  uint64_t *size)
{
	uint8_t *data;

	if (!(inode->i_flags & EXT4_EXTENTS_FL))
		die("this inode does not use extents");
	*size = inode_size(inode);
	data = calloc(1, *size ? *size : 1);
	if (!data)
		die("out of memory");
	walk_node(fs, inode->i_block, data, *size);
	return data;
}

typedef uint32_t (*entry_fn)(const struct ext4_dirent *de, void *arg);

/*
 * Call fn for every entry in use, until it returns non-zero.
 * The hash tree of a large directory hides inside entries with inode 0,
 * so a plain scan of all blocks sees every name exactly once.
 */
static uint32_t scan_dir(const struct fs *fs, const struct ext4_inode *dir,
			 entry_fn fn, void *arg)
{
	uint64_t size, off = 0;
	uint32_t ret = 0;
	uint8_t *data;

	if (S_TYPE(dir->i_mode) != S_TYPE_DIR)
		die("not a directory");
	data = read_file(fs, dir, &size);
	while (!ret && off + 8 <= size) {
		const struct ext4_dirent *de = (const void *)(data + off);

		if (de->rec_len < 8 || de->rec_len > size - off)
			die("broken directory entry");
		if (de->inode)
			ret = fn(de, arg);
		off += de->rec_len;
	}
	free(data);
	return ret;
}

struct name {
	const char *s;
	size_t len;
};

static uint32_t match_name(const struct ext4_dirent *de, void *arg)
{
	const struct name *name = arg;

	if (de->name_len == name->len && !memcmp(de->name, name->s, name->len))
		return de->inode;
	return 0;
}

/* "/a/b/c" or a plain inode number -> inode number */
static uint32_t resolve(const struct fs *fs, const char *path)
{
	uint32_t ino = EXT4_ROOT_INO;
	const char *p = path;
	struct ext4_inode dir;
	struct name name;

	if (path[0] != '/')
		return strtoul(path, NULL, 10);

	while (*p) {
		if (*p == '/') {
			p++;
			continue;
		}
		name.s = p;
		name.len = strcspn(p, "/");
		p += name.len;

		read_inode(fs, ino, &dir);
		ino = scan_dir(fs, &dir, match_name, &name);
		if (!ino)
			die("%s: no such file or directory", path);
	}
	return ino;
}

static uint32_t print_entry(const struct ext4_dirent *de, void *arg)
{
	printf("%u %.*s\n", de->inode, de->name_len, de->name);
	return 0;
}

static void cmd_info(const struct fs *fs)
{
	uint32_t i;

	printf("block size: %u\n", fs->block_size);
	printf("inode size: %u\n", fs->inode_size);
	printf("inodes: %u\n", fs->sb.s_inodes_count);
	printf("blocks: %u\n", fs->sb.s_blocks_count_lo);
	printf("inodes per group: %u\n", fs->sb.s_inodes_per_group);
	printf("groups: %u\n", fs->groups);
	for (i = 0; i < fs->groups; i++)
		printf("group %u: inode table at %llu\n", i,
		       (unsigned long long)inode_table(fs, i));
}

static void cmd_stat(const struct fs *fs, uint32_t ino)
{
	struct ext4_inode inode;

	read_inode(fs, ino, &inode);
	printf("inode: %u\n", ino);
	printf("mode: %o\n", inode.i_mode);
	printf("size: %llu\n", (unsigned long long)inode_size(&inode));
	printf("links: %u\n", inode.i_links_count);
	printf("flags: 0x%x\n", inode.i_flags);
}

static void cmd_cat(const struct fs *fs, uint32_t ino)
{
	struct ext4_inode inode;
	uint64_t size;
	uint8_t *data;

	read_inode(fs, ino, &inode);
	if (S_TYPE(inode.i_mode) != S_TYPE_REG)
		die("not a regular file");
	data = read_file(fs, &inode, &size);
	if (fwrite(data, 1, size, stdout) != size || fflush(stdout))
		die("write failed");
	free(data);
}

static void cmd_ls(const struct fs *fs, uint32_t ino)
{
	struct ext4_inode inode;

	read_inode(fs, ino, &inode);
	scan_dir(fs, &inode, print_entry, NULL);
}

int main(int argc, char **argv)
{
	const char *cmd;
	struct fs fs;

	if (argc < 3)
		die("usage: ext4cat IMAGE info|stat|cat|ls [INO|/path]");
	open_fs(&fs, argv[1]);
	cmd = argv[2];
	if (!strcmp(cmd, "info"))
		cmd_info(&fs);
	else if (argc < 4)
		die("%s needs an inode number or a path", cmd);
	else if (!strcmp(cmd, "stat"))
		cmd_stat(&fs, resolve(&fs, argv[3]));
	else if (!strcmp(cmd, "cat"))
		cmd_cat(&fs, resolve(&fs, argv[3]));
	else if (!strcmp(cmd, "ls"))
		cmd_ls(&fs, resolve(&fs, argv[3]));
	else
		die("unknown command %s", cmd);
	return 0;
}
