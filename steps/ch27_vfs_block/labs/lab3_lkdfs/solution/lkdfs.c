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

static struct inode *lkdfs_new_inode(struct super_block *sb,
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
 */
static struct lkdfs_entry *lkdfs_find(struct inode *dir,
				      const struct qstr *name)
{
	struct lkdfs_dir *d = dir->i_private;
	struct lkdfs_entry *e;

	list_for_each_entry(e, &d->entries, sibling)
		if (e->len == name->len && !memcmp(e->name, name->name, e->len))
			return e;
	return NULL;
}

static struct dentry *lkdfs_lookup(struct inode *dir, struct dentry *dentry,
				   unsigned int flags)
{
	struct lkdfs_entry *e;
	struct inode *inode = NULL;

	if (dentry->d_name.len > NAME_MAX)
		return ERR_PTR(-ENAMETOOLONG);
	e = lkdfs_find(dir, &dentry->d_name);
	if (e) {
		inode = e->inode;
		ihold(inode);		/* the dentry gets its own reference */
	}
	/* with inode == NULL this caches "no such name" */
	return d_splice_alias(inode, dentry);
}

/* A new inode with a name in dir. */
static int lkdfs_mknod(struct inode *dir, struct dentry *dentry, umode_t mode)
{
	struct lkdfs_sb *sbi = dir->i_sb->s_fs_info;
	struct lkdfs_dir *d = dir->i_private;
	const struct qstr *name = &dentry->d_name;
	struct lkdfs_entry *e;
	struct inode *inode;

	e = kmalloc(struct_size(e, name, name->len), GFP_KERNEL);
	if (!e)
		return -ENOMEM;
	inode = lkdfs_new_inode(dir->i_sb, dir, mode);
	if (!inode) {
		kfree(e);
		return -ENOMEM;
	}

	e->len = name->len;
	memcpy(e->name, name->name, name->len);
	e->inode = inode;		/* keeps the first reference */
	e->cookie = d->next_cookie++;
	list_add_tail(&e->sibling, &d->entries);
	mutex_lock(&sbi->lock);
	list_add(&e->all, &sbi->all_entries);
	mutex_unlock(&sbi->lock);

	ihold(inode);
	d_instantiate(dentry, inode);
	inode_set_mtime_to_ts(dir, inode_set_ctime_current(dir));
	return 0;
}

static int lkdfs_create(struct mnt_idmap *idmap, struct inode *dir,
			struct dentry *dentry, umode_t mode, bool excl)
{
	return lkdfs_mknod(dir, dentry, mode | S_IFREG);
}

static struct dentry *lkdfs_mkdir(struct mnt_idmap *idmap, struct inode *dir,
				  struct dentry *dentry, umode_t mode)
{
	int ret = lkdfs_mknod(dir, dentry, mode | S_IFDIR);

	if (!ret)
		inc_nlink(dir);		/* the child's ".." */
	return ERR_PTR(ret);
}

static void lkdfs_remove_entry(struct inode *dir, struct lkdfs_entry *e)
{
	struct lkdfs_sb *sbi = dir->i_sb->s_fs_info;

	list_del(&e->sibling);
	mutex_lock(&sbi->lock);
	list_del(&e->all);
	mutex_unlock(&sbi->lock);
	inode_set_mtime_to_ts(dir, inode_set_ctime_current(dir));
	inode_set_ctime_current(e->inode);
	/* an open file or a dentry may still hold the inode */
	iput(e->inode);
	kfree(e);
}

static int lkdfs_unlink(struct inode *dir, struct dentry *dentry)
{
	struct lkdfs_entry *e = lkdfs_find(dir, &dentry->d_name);

	if (!e)
		return -ENOENT;
	drop_nlink(d_inode(dentry));
	lkdfs_remove_entry(dir, e);
	return 0;
}

static int lkdfs_rmdir(struct inode *dir, struct dentry *dentry)
{
	struct inode *inode = d_inode(dentry);
	struct lkdfs_dir *d = inode->i_private;
	struct lkdfs_entry *e = lkdfs_find(dir, &dentry->d_name);

	if (!e)
		return -ENOENT;
	/* simple_empty() would only look at the dentries that are cached */
	if (!list_empty(&d->entries))
		return -ENOTEMPTY;
	clear_nlink(inode);
	drop_nlink(dir);
	lkdfs_remove_entry(dir, e);
	return 0;
}

static int lkdfs_iterate(struct file *file, struct dir_context *ctx)
{
	struct lkdfs_dir *d = file_inode(file)->i_private;
	struct lkdfs_entry *e;

	if (!dir_emit_dots(file, ctx))
		return 0;
	list_for_each_entry(e, &d->entries, sibling) {
		if (e->cookie < ctx->pos)
			continue;
		ctx->pos = e->cookie;
		if (!dir_emit(ctx, e->name, e->len, e->inode->i_ino,
			      fs_umode_to_dtype(e->inode->i_mode)))
			return 0;	/* buffer full: resume here */
		ctx->pos++;
	}
	return 0;
}

static const struct inode_operations lkdfs_dir_iops = {
	.lookup		= lkdfs_lookup,
	.create		= lkdfs_create,
	.mkdir		= lkdfs_mkdir,
	.unlink		= lkdfs_unlink,
	.rmdir		= lkdfs_rmdir,
};

static const struct file_operations lkdfs_dir_fops = {
	.iterate_shared	= lkdfs_iterate,
	.read		= generic_read_dir,
	.llseek		= generic_file_llseek,
};

/* ---- file contents ---- */

/* A page that is not in the cache was never written: it is all zeros. */
static int lkdfs_read_folio(struct file *file, struct folio *folio)
{
	folio_zero_range(folio, 0, folio_size(folio));
	folio_mark_uptodate(folio);
	folio_unlock(folio);
	return 0;
}

static int lkdfs_write_end(const struct kiocb *iocb,
			   struct address_space *mapping, loff_t pos,
			   unsigned int len, unsigned int copied,
			   struct folio *folio, void *fsdata)
{
	struct inode *inode = mapping->host;
	loff_t end = pos + copied;

	if (!folio_test_uptodate(folio)) {
		/* write_begin zeroed around the range, fill what is left */
		if (copied < len)
			folio_zero_range(folio,
					 offset_in_folio(folio, pos) + copied,
					 len - copied);
		folio_mark_uptodate(folio);
	}
	/* i_rwsem is held, so nobody else changes i_size */
	if (end > i_size_read(inode))
		i_size_write(inode, end);
	folio_mark_dirty(folio);
	folio_unlock(folio);
	folio_put(folio);
	return copied;
}

static const struct address_space_operations lkdfs_aops = {
	.read_folio	= lkdfs_read_folio,
	.write_begin	= simple_write_begin,
	.write_end	= lkdfs_write_end,
	.dirty_folio	= noop_dirty_folio,
};

static const struct file_operations lkdfs_file_fops = {
	.read_iter	= generic_file_read_iter,
	.write_iter	= generic_file_write_iter,
	.mmap_prepare	= generic_file_mmap_prepare,
	.llseek		= generic_file_llseek,
	.fsync		= noop_fsync,
};

static const struct inode_operations lkdfs_file_iops = {
	.setattr	= simple_setattr,
	.getattr	= simple_getattr,
};

/* ---- superblock and mount ---- */

static void lkdfs_evict_inode(struct inode *inode)
{
	truncate_inode_pages_final(&inode->i_data);
	clear_inode(inode);
	if (S_ISDIR(inode->i_mode))
		kfree(inode->i_private);
}

static const struct super_operations lkdfs_sops = {
	.statfs		= simple_statfs,
	.evict_inode	= lkdfs_evict_inode,
};

static int lkdfs_fill_super(struct super_block *sb, struct fs_context *fc)
{
	struct lkdfs_sb *sbi;
	struct inode *root;

	sbi = kzalloc(sizeof(*sbi), GFP_KERNEL);
	if (!sbi)
		return -ENOMEM;
	mutex_init(&sbi->lock);
	INIT_LIST_HEAD(&sbi->all_entries);
	sb->s_fs_info = sbi;		/* freed in kill_sb */

	sb->s_magic = LKDFS_MAGIC;
	sb->s_blocksize = PAGE_SIZE;
	sb->s_blocksize_bits = PAGE_SHIFT;
	sb->s_maxbytes = MAX_LFS_FILESIZE;
	sb->s_time_gran = 1;
	sb->s_op = &lkdfs_sops;

	root = lkdfs_new_inode(sb, NULL, S_IFDIR | 0755);
	if (!root)
		return -ENOMEM;
	sb->s_root = d_make_root(root);
	if (!sb->s_root)
		return -ENOMEM;
	return 0;
}

static int lkdfs_get_tree(struct fs_context *fc)
{
	return get_tree_nodev(fc, lkdfs_fill_super);
}

static const struct fs_context_operations lkdfs_context_ops = {
	.get_tree	= lkdfs_get_tree,
};

static int lkdfs_init_fs_context(struct fs_context *fc)
{
	fc->ops = &lkdfs_context_ops;
	return 0;
}

static void lkdfs_kill_sb(struct super_block *sb)
{
	struct lkdfs_sb *sbi = sb->s_fs_info;
	struct lkdfs_entry *e, *next;

	/*
	 * Give back the references of the names first: the VFS expects that
	 * no inode is held when it tears the superblock down.
	 */
	if (sbi)
		list_for_each_entry_safe(e, next, &sbi->all_entries, all) {
			iput(e->inode);
			kfree(e);
		}
	kill_anon_super(sb);
	kfree(sbi);
}

static struct file_system_type lkdfs_type = {
	.owner		 = THIS_MODULE,
	.name		 = "lkdfs",
	.init_fs_context = lkdfs_init_fs_context,
	.kill_sb	 = lkdfs_kill_sb,
};
MODULE_ALIAS_FS("lkdfs");

static int __init lkdfs_init(void)
{
	return register_filesystem(&lkdfs_type);
}

static void __exit lkdfs_exit(void)
{
	unregister_filesystem(&lkdfs_type);
}

module_init(lkdfs_init);
module_exit(lkdfs_exit);
MODULE_DESCRIPTION("a very small file system");
MODULE_LICENSE("GPL");
