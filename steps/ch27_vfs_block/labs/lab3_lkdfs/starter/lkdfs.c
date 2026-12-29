// SPDX-License-Identifier: GPL-2.0
/*
 * lkdfs: a very small file system that lives in memory.
 *
 * Every directory keeps its own list of names. The dentry cache is only a
 * cache of that list: it may be dropped at any time and ->lookup() fills it
 * again. File contents live in the page cache and nowhere else.
 */
#include <linux/fs.h>
#include <linux/fs_context.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/pagemap.h>
#include <linux/slab.h>

#define LKDFS_MAGIC	0x6c6b6466	/* "lkdf" */

/* one name in one directory */
struct lkdfs_entry {
	struct list_head sibling;	/* in the directory's list */
	struct list_head all;		/* in the list of the superblock */
	struct inode *inode;		/* holds a reference */
	loff_t cookie;			/* position for readdir, never reused */
	unsigned int len;
	char name[];
};

/* what a directory inode owns, in inode->i_private */
struct lkdfs_dir {
	struct list_head entries;	/* sorted by cookie */
	loff_t next_cookie;
};

struct lkdfs_sb {
	struct mutex lock;		/* protects all_entries */
	struct list_head all_entries;	/* so that unmount finds them */
};

static const struct inode_operations lkdfs_dir_iops;
static const struct file_operations lkdfs_dir_fops;
static const struct file_operations lkdfs_file_fops;
static const struct inode_operations lkdfs_file_iops;
static const struct address_space_operations lkdfs_aops;

/* Given: a new inode, ready to be connected to a dentry. */
static __maybe_unused struct inode *lkdfs_new_inode(struct super_block *sb,
						  const struct inode *dir, umode_t mode)
{
	struct inode *inode = new_inode(sb);
	struct lkdfs_dir *d;

	if (!inode)
		return NULL;
	inode->i_ino = get_next_ino();
	inode_init_owner(&nop_mnt_idmap, inode, dir, mode);
	simple_inode_init_ts(inode);

	if (S_ISDIR(mode)) {
		d = kzalloc(sizeof(*d), GFP_KERNEL);
		if (!d) {
			iput(inode);
			return NULL;
		}
		INIT_LIST_HEAD(&d->entries);
		d->next_cookie = 2;	/* 0 and 1 are "." and ".." */
		inode->i_private = d;
		inode->i_op = &lkdfs_dir_iops;
		inode->i_fop = &lkdfs_dir_fops;
		inc_nlink(inode);	/* the "." entry */
	} else {
		inode->i_op = &lkdfs_file_iops;
		inode->i_fop = &lkdfs_file_fops;
		inode->i_mapping->a_ops = &lkdfs_aops;
		/* there is nowhere to write these pages to: keep them */
		mapping_set_unevictable(inode->i_mapping);
	}
	return inode;
}

/* ---- names ---- */

/*
 * The VFS holds dir->i_rwsem here: shared for lookup and readdir, exclusive
 * for create, mkdir, unlink and rmdir. So the list needs no lock of its own.
 *
 * TODO(2): write ->lookup(), ->create() and ->iterate_shared(), and the
 * helpers they need. Fill in the two tables below.
 *
 * TODO(4): write ->unlink(), ->mkdir() and ->rmdir().
 */

static const struct inode_operations lkdfs_dir_iops = {
	/* TODO(2), TODO(4) */
};

static const struct file_operations lkdfs_dir_fops = {
	/* TODO(2): .iterate_shared */
	.read		= generic_read_dir,
	.llseek		= generic_file_llseek,
};

/* ---- file contents ---- */

/*
 * TODO(3): the page cache is the only place where the data lives. Write
 * ->read_folio() and ->write_end() (->write_begin() can be
 * simple_write_begin()), and fill in the tables.
 */
static const struct address_space_operations lkdfs_aops = {
	/* TODO(3) */
};

static const struct file_operations lkdfs_file_fops = {
	/* TODO(3) */
	.llseek		= generic_file_llseek,
};

static const struct inode_operations lkdfs_file_iops = {
	.setattr	= simple_setattr,
	.getattr	= simple_getattr,
};

/* ---- superblock and mount ---- */

static void __maybe_unused lkdfs_evict_inode(struct inode *inode)
{
	truncate_inode_pages_final(&inode->i_data);
	clear_inode(inode);
	if (S_ISDIR(inode->i_mode))
		kfree(inode->i_private);
}

static const struct super_operations __maybe_unused lkdfs_sops = {
	.statfs		= simple_statfs,
	.evict_inode	= lkdfs_evict_inode,
};

/*
 * TODO(1): write lkdfs_fill_super() (set up *sb and the root directory),
 * ->get_tree() and ->init_fs_context().
 */

static void lkdfs_kill_sb(struct super_block *sb)
{
	struct lkdfs_sb *sbi = sb->s_fs_info;

	/* TODO(4): release what the names hold, before kill_anon_super(). */
	kill_anon_super(sb);
	kfree(sbi);
}

/* TODO(1): fill in the file system type */
static struct file_system_type __maybe_unused lkdfs_type = {
	.owner		 = THIS_MODULE,
	.name		 = "lkdfs",
	.kill_sb	 = lkdfs_kill_sb,
};
MODULE_ALIAS_FS("lkdfs");

static int __init lkdfs_init(void)
{
	/* TODO(1): register the file system */
	return 0;
}

static void __exit lkdfs_exit(void)
{
	/* TODO(1) */
}

module_init(lkdfs_init);
module_exit(lkdfs_exit);
MODULE_DESCRIPTION("a very small file system");
MODULE_LICENSE("GPL");
