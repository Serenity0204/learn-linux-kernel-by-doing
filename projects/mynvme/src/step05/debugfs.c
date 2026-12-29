// SPDX-License-Identifier: GPL-2.0
/*
 * /sys/kernel/debug/mynvme/<pci name>/
 *   info       registers, decoded
 *   id         what Identify said about the controller and the namespace
 *   admin_cmd  write "opcode cdw10 [count]", then read the outcome
 *   io         write "read|write <lba> <blocks> [offset]", then read the status
 *   data       the bytes that "io" writes, or has read
 */
#include <linux/debugfs.h>
#include <linux/seq_file.h>
#include <linux/slab.h>
#include <linux/string.h>
#include <linux/uaccess.h>

#include "mynvme.h"
#include "regs.h"

static struct dentry *mynvme_root;

static int info_show(struct seq_file *m, void *unused)
{
	struct mynvme_ctrl *ctrl = m->private;
	void __iomem *bar = ctrl->bar;
	u64 cap = ctrl->cap;

	seq_printf(m, "cap     %#018llx\n", cap);
	seq_printf(m, "vs      %#010x\n", ctrl->vs);
	seq_printf(m, "mqes    %llu\n", NVME_CAP_MQES(cap));
	seq_printf(m, "cqr     %llu\n", (cap >> 16) & 1);
	seq_printf(m, "to      %llu\n", NVME_CAP_TIMEOUT(cap));
	seq_printf(m, "dstrd   %llu\n", NVME_CAP_STRIDE(cap));
	seq_printf(m, "css     %#llx\n", NVME_CAP_CSS(cap));
	seq_printf(m, "mpsmin  %llu\n", NVME_CAP_MPSMIN(cap));
	seq_printf(m, "mpsmax  %llu\n", NVME_CAP_MPSMAX(cap));
	/* read now, not remembered */
	seq_printf(m, "cc      %#010x\n", readl(bar + NVME_REG_CC));
	seq_printf(m, "csts    %#010x\n", readl(bar + NVME_REG_CSTS));
	seq_printf(m, "aqa     %#010x\n", readl(bar + NVME_REG_AQA));
	seq_printf(m, "asq     %#018llx\n", lo_hi_readq(bar + NVME_REG_ASQ));
	seq_printf(m, "acq     %#018llx\n", lo_hi_readq(bar + NVME_REG_ACQ));
	return 0;
}
DEFINE_SHOW_ATTRIBUTE(info);

/* Identify pads its strings with spaces and has no terminating NUL. */
static void show_string(struct seq_file *m, const char *name, const char *s,
			int len)
{
	while (len && (s[len - 1] == ' ' || !s[len - 1]))
		len--;
	seq_printf(m, "%-10s%.*s\n", name, len, s);
}

static int id_show(struct seq_file *m, void *unused)
{
	struct mynvme_ctrl *ctrl = m->private;

	show_string(m, "sn", ctrl->serial, sizeof(ctrl->serial));
	show_string(m, "mn", ctrl->model, sizeof(ctrl->model));
	show_string(m, "fr", ctrl->firmware, sizeof(ctrl->firmware));
	seq_printf(m, "mdts      %u\n", ctrl->mdts);
	seq_printf(m, "max_bytes %u\n", ctrl->max_bytes);
	seq_printf(m, "vwc       %u\n", ctrl->vwc);
	seq_printf(m, "lba_size  %u\n", 1U << ctrl->lba_shift);
	seq_printf(m, "nsze      %llu\n", ctrl->nsze);
	return 0;
}
DEFINE_SHOW_ATTRIBUTE(id);

/*
 * Sends the command "count" times. Stops at the first one that fails or whose
 * result differs from the first. Only commands without a data buffer are let
 * through: anything else would make the device write to address 0.
 */
static ssize_t admin_cmd_write(struct file *file, const char __user *ubuf,
			       size_t len, loff_t *off)
{
	struct mynvme_ctrl *ctrl = file->private_data;
	unsigned int opcode, cdw10, count = 1, i;
	u32 result = 0, first = 0;
	char buf[64] = {};
	int ret = 0;

	if (len >= sizeof(buf))
		return -EINVAL;
	if (copy_from_user(buf, ubuf, len))
		return -EFAULT;
	if (sscanf(buf, "%i %i %i", &opcode, &cdw10, &count) < 2)
		return -EINVAL;
	if (!(opcode == nvme_admin_get_features &&
	      cdw10 == NVME_FEAT_NUM_QUEUES) && opcode != 0x7f)
		return -EINVAL;
	if (!count || count > 1000)
		return -EINVAL;

	for (i = 0; i < count; i++) {
		struct nvme_command cmd = {};

		cmd.common.opcode = opcode;
		cmd.common.cdw10 = cpu_to_le32(cdw10);
		result = 0;
		ret = mynvme_admin_sync(ctrl, &cmd, &result);
		if (!i)
			first = result;
		if (ret || result != first)
			break;
	}

	/* two writers at once would mix these up; good enough for debugging */
	ctrl->dbg_status = ret > 0 ? ret : 0;
	ctrl->dbg_result = result;
	ctrl->dbg_ok = i;
	return ret < 0 ? ret : len;
}

static ssize_t admin_cmd_read(struct file *file, char __user *ubuf,
			      size_t len, loff_t *off)
{
	struct mynvme_ctrl *ctrl = file->private_data;
	char buf[64];
	int n;

	n = scnprintf(buf, sizeof(buf), "status=%#x result=%#x ok=%u\n",
		      ctrl->dbg_status, ctrl->dbg_result, ctrl->dbg_ok);
	return simple_read_from_buffer(ubuf, len, off, buf, n);
}

static const struct file_operations admin_cmd_fops = {
	.owner = THIS_MODULE,
	.open = simple_open,
	.read = admin_cmd_read,
	.write = admin_cmd_write,
};

/*
 * Moves "blocks" blocks between the disk and a buffer of separate pages. The
 * data starts "offset" bytes into the first page. Separate pages, so that
 * their addresses have nothing to do with each other: the PRPs must name
 * every one of them.
 */
static int run_io(struct mynvme_ctrl *ctrl, bool write, u64 lba, u32 blocks,
		  u32 offset)
{
	unsigned int len = blocks << ctrl->lba_shift;
	unsigned int nr = DIV_ROUND_UP(offset + len, PAGE_SIZE);
	unsigned int i, left = len;
	struct scatterlist *sgl;
	int ret = -ENOMEM;

	sgl = kmalloc_array(nr, sizeof(*sgl), GFP_KERNEL);
	if (!sgl)
		return -ENOMEM;
	sg_init_table(sgl, nr);
	for (i = 0; i < nr; i++) {
		struct page *page = alloc_page(GFP_KERNEL);
		unsigned int off = i ? 0 : offset;
		unsigned int n = min_t(unsigned int, left, PAGE_SIZE - off);

		if (!page)
			goto out;
		/* what a read does not overwrite stays recognizable */
		memset(page_address(page), 0xee, PAGE_SIZE);
		sg_set_page(&sgl[i], page, n, off);
		left -= n;
	}

	if (write)
		sg_copy_from_buffer(sgl, nr, ctrl->data, len);
	ret = mynvme_rw_sync(ctrl, write, lba, blocks, sgl, nr);
	if (!write && !ret) {
		sg_copy_to_buffer(sgl, nr, ctrl->data, len);
		ctrl->data_len = len;
	}
out:
	while (i--)
		__free_page(sg_page(&sgl[i]));
	kfree(sgl);
	return ret;
}

static ssize_t io_write(struct file *file, const char __user *ubuf,
			size_t len, loff_t *ppos)
{
	struct mynvme_ctrl *ctrl = file_inode(file)->i_private;
	char buf[64], dir[8];
	u32 blocks, offset = 0;
	u64 lba;
	int n, ret;

	if (len >= sizeof(buf))
		return -EINVAL;
	if (copy_from_user(buf, ubuf, len))
		return -EFAULT;
	buf[len] = '\0';
	n = sscanf(buf, "%7s %llu %u %u", dir, &lba, &blocks, &offset);
	if (n < 3 || (strcmp(dir, "read") && strcmp(dir, "write")))
		return -EINVAL;
	/* the lba is not checked here: that is the controller's job */
	if (!blocks || blocks > ctrl->max_bytes >> ctrl->lba_shift ||
	    offset >= PAGE_SIZE || offset % 4)
		return -EINVAL;

	mutex_lock(&ctrl->dbg_lock);
	if (dir[0] == 'w' && ctrl->data_len < blocks << ctrl->lba_shift)
		ret = -ENODATA;		/* not enough written to "data" */
	else
		ret = run_io(ctrl, dir[0] == 'w', lba, blocks, offset);
	ctrl->rw_status = ret;
	mutex_unlock(&ctrl->dbg_lock);
	if (ret)
		return ret < 0 ? ret : -EIO;
	return len;
}

static ssize_t io_read(struct file *file, char __user *ubuf, size_t len,
		       loff_t *ppos)
{
	struct mynvme_ctrl *ctrl = file_inode(file)->i_private;
	char buf[32];
	int n;

	n = scnprintf(buf, sizeof(buf), "status=%#x\n", ctrl->rw_status);
	return simple_read_from_buffer(ubuf, len, ppos, buf, n);
}

static const struct file_operations io_fops = {
	.owner = THIS_MODULE,
	.write = io_write,
	.read = io_read,
};

static ssize_t data_write(struct file *file, const char __user *ubuf,
			  size_t len, loff_t *ppos)
{
	struct mynvme_ctrl *ctrl = file_inode(file)->i_private;
	ssize_t ret;

	mutex_lock(&ctrl->dbg_lock);
	ret = simple_write_to_buffer(ctrl->data, ctrl->max_bytes, ppos, ubuf,
				     len);
	if (ret > 0)
		ctrl->data_len = *ppos;
	mutex_unlock(&ctrl->dbg_lock);
	return ret;
}

static ssize_t data_read(struct file *file, char __user *ubuf, size_t len,
			 loff_t *ppos)
{
	struct mynvme_ctrl *ctrl = file_inode(file)->i_private;
	ssize_t ret;

	mutex_lock(&ctrl->dbg_lock);
	ret = simple_read_from_buffer(ubuf, len, ppos, ctrl->data,
				      ctrl->data_len);
	mutex_unlock(&ctrl->dbg_lock);
	return ret;
}

static const struct file_operations data_fops = {
	.owner = THIS_MODULE,
	.write = data_write,
	.read = data_read,
};

void mynvme_debugfs_init(void)
{
	mynvme_root = debugfs_create_dir(KBUILD_MODNAME, NULL);
}

void mynvme_debugfs_exit(void)
{
	debugfs_remove(mynvme_root);
}

void mynvme_debugfs_add(struct mynvme_ctrl *ctrl)
{
	/* debugfs is only a window: errors are deliberately not checked */
	ctrl->dir = debugfs_create_dir(pci_name(ctrl->pdev), mynvme_root);
	debugfs_create_file("info", 0400, ctrl->dir, ctrl, &info_fops);
	debugfs_create_file("admin_cmd", 0600, ctrl->dir, ctrl,
			    &admin_cmd_fops);
	debugfs_create_file("id", 0400, ctrl->dir, ctrl, &id_fops);
	mutex_init(&ctrl->dbg_lock);
	ctrl->data = kvzalloc(ctrl->max_bytes, GFP_KERNEL);
	if (ctrl->data) {
		debugfs_create_file("io", 0600, ctrl->dir, ctrl, &io_fops);
		debugfs_create_file("data", 0600, ctrl->dir, ctrl, &data_fops);
	}
	ctrl->armed = true;
}

void mynvme_debugfs_remove(struct mynvme_ctrl *ctrl)
{
	debugfs_remove(ctrl->dir);
	kvfree(ctrl->data);
}
