/* SPDX-License-Identifier: GPL-2.0 */
/*
 * The parts of the ext4 disk format that this lab needs.
 * All numbers on the disk are little-endian.
 * Compare with fs/ext4/ext4.h and fs/ext4/ext4_extents.h.
 */
#ifndef EXT4FMT_H
#define EXT4FMT_H

#include <stdint.h>

#define EXT4_SB_OFFSET		1024	/* the superblock starts here, in bytes */
#define EXT4_MAGIC		0xEF53
#define EXT4_ROOT_INO		2

#define INCOMPAT_FILETYPE	0x0002
#define INCOMPAT_EXTENTS	0x0040
#define INCOMPAT_64BIT		0x0080
#define INCOMPAT_INLINE_DATA	0x8000

#define EXT4_EXTENTS_FL		0x00080000	/* i_flags: i_block holds an extent tree */
#define EXT4_EXT_MAGIC		0xF30A
#define EXT4_UNWRITTEN		32768	/* ee_len above this: allocated, never written */

#define S_TYPE(mode)		((mode) & 0xF000)
#define S_TYPE_DIR		0x4000
#define S_TYPE_REG		0x8000

struct ext4_super {			/* only the start of the 1024 bytes */
	uint32_t s_inodes_count;
	uint32_t s_blocks_count_lo;
	uint32_t s_r_blocks_count_lo;
	uint32_t s_free_blocks_count_lo;
	uint32_t s_free_inodes_count;	/* 0x10 */
	uint32_t s_first_data_block;	/* 1 if blocks are 1 KiB, else 0 */
	uint32_t s_log_block_size;	/* block size = 1024 << this */
	uint32_t s_log_cluster_size;
	uint32_t s_blocks_per_group;	/* 0x20 */
	uint32_t s_clusters_per_group;
	uint32_t s_inodes_per_group;
	uint32_t s_mtime;
	uint32_t s_wtime;		/* 0x30 */
	uint16_t s_mnt_count;
	uint16_t s_max_mnt_count;
	uint16_t s_magic;		/* 0x38 */
	uint16_t s_state;
	uint16_t s_errors;
	uint16_t s_minor_rev_level;
	uint32_t s_lastcheck;		/* 0x40 */
	uint32_t s_checkinterval;
	uint32_t s_creator_os;
	uint32_t s_rev_level;
	uint16_t s_def_resuid;		/* 0x50 */
	uint16_t s_def_resgid;
	uint32_t s_first_ino;
	uint16_t s_inode_size;		/* 0x58 */
	uint16_t s_block_group_nr;
	uint32_t s_feature_compat;
	uint32_t s_feature_incompat;	/* 0x60 */
	uint32_t s_feature_ro_compat;
	uint8_t  s_unused[0xFE - 0x68];
	uint16_t s_desc_size;		/* 0xFE: group descriptor size with 64bit */
};

struct ext4_group_desc {		/* 32 bytes, or s_desc_size with 64bit */
	uint32_t bg_block_bitmap_lo;
	uint32_t bg_inode_bitmap_lo;
	uint32_t bg_inode_table_lo;	/* 0x08 */
	uint8_t  bg_unused[0x28 - 0x0C];
	uint32_t bg_inode_table_hi;	/* 0x28: exists only if desc_size > 32 */
};

struct ext4_inode {			/* the first 128 bytes of an on-disk inode */
	uint16_t i_mode;
	uint16_t i_uid;
	uint32_t i_size_lo;		/* 0x04 */
	uint32_t i_atime;
	uint32_t i_ctime;
	uint32_t i_mtime;		/* 0x10 */
	uint32_t i_dtime;
	uint16_t i_gid;
	uint16_t i_links_count;		/* 0x1A */
	uint32_t i_blocks_lo;
	uint32_t i_flags;		/* 0x20 */
	uint32_t i_osd1;
	uint8_t  i_block[60];		/* 0x28: root of the extent tree */
	uint32_t i_generation;		/* 0x64 */
	uint32_t i_file_acl_lo;
	uint32_t i_size_high;		/* 0x6C */
	uint8_t  i_rest[128 - 0x70];
};

struct ext4_extent_header {		/* at the start of every tree node */
	uint16_t eh_magic;
	uint16_t eh_entries;
	uint16_t eh_max;
	uint16_t eh_depth;		/* 0: the entries are extents, else indexes */
	uint32_t eh_generation;
};

struct ext4_extent {			/* leaf entry */
	uint32_t ee_block;		/* first block of the file it covers */
	uint16_t ee_len;
	uint16_t ee_start_hi;
	uint32_t ee_start_lo;		/* first block on the disk */
};

struct ext4_extent_idx {		/* entry of an inner node */
	uint32_t ei_block;
	uint32_t ei_leaf_lo;		/* disk block of the child node */
	uint16_t ei_leaf_hi;
	uint16_t ei_unused;
};

struct ext4_dirent {			/* directory entry, variable length */
	uint32_t inode;			/* 0: unused space */
	uint16_t rec_len;		/* from this entry to the next */
	uint8_t  name_len;
	uint8_t  file_type;
	char     name[];
};

_Static_assert(sizeof(struct ext4_super) == 0x100, "superblock layout");
_Static_assert(sizeof(struct ext4_inode) == 128, "inode layout");
_Static_assert(sizeof(struct ext4_extent) == 12, "extent layout");

#endif
