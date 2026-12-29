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

static void __attribute__((unused)) read_block(const struct fs *fs, void *buf, uint64_t block)
{
	disk_read(fs, buf, fs->block_size, block * fs->block_size);
}

static void open_fs(struct fs *fs, const char *image)
{
	struct ext4_super *sb = &fs->sb;

	fs->fd = open(image, O_RDONLY);
	if (fs->fd < 0)
		die("cannot open %s", image);

	/*
	 * TODO(1): read the superblock into *sb, check the magic number,
	 * then fill in block_size, inode_size, desc_size and groups.
	 */
	(void)sb;
	die("TODO(1): the superblock is not read yet");
}

/* The block where the inode table of one group starts. */
static uint64_t inode_table(const struct fs *fs, uint32_t group)
{
	/* TODO(1): read the group descriptor, return where its inode table starts. */
	return 0;
}

static void read_inode(const struct fs *fs, uint32_t ino, struct ext4_inode *inode)
{
	/* TODO(2): which group, which slot in its table? Then read the inode. */
	die("TODO(2): read_inode");
}

static uint64_t inode_size(const struct ext4_inode *inode)
{
	return inode->i_size_lo | (uint64_t)inode->i_size_high << 32;
}

/*
 * TODO(3): write a function that walks the extent tree, whose root node is
 * inode->i_block, and copies the mapped blocks to their places in data
 * (size bytes, zeros at the start, so holes need no work).
 */

/* The whole file in memory. Good enough for the small files of this lab. */
static uint8_t *read_file(const struct fs *fs, const struct ext4_inode *inode,
			  uint64_t *size)
{
	/*
	 * TODO(3): allocate inode_size(inode) zeroed bytes, fill them from
	 * the extent tree, store the size in *size, return the buffer.
	 */
	die("TODO(3): read_file");
	return NULL;
}

/*
 * TODO(4): write the helpers you need to go through a directory, and use
 * them in resolve() and cmd_ls().
 */

/* "/a/b/c" or a plain inode number -> inode number */
static uint32_t resolve(const struct fs *fs, const char *path)
{
	if (path[0] != '/')
		return strtoul(path, NULL, 10);
	die("TODO(4): path lookup");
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
	/* TODO(4): print "<inode number> <name>", one entry per line. */
	die("TODO(4): ls");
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
