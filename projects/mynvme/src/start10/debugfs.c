// SPDX-License-Identifier: GPL-2.0
/*
 * /sys/kernel/debug/mynvme/<pci name>/
 *   info       registers, decoded
 *   id         what Identify said about the controller and the namespace
 *   admin_cmd  write "opcode cdw10 [count]", then read the outcome
 *   stats      what timeouts and resets have done so far
 * fault injection:
 *   drop       the next N I/O commands never reach the device
 *   noirq      the next N interrupts of I/O queues are ignored
 *   gone       1: the controller ignores all writes and reads as removed
 */
#include <linux/debugfs.h>
#include <linux/seq_file.h>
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

static int stats_show(struct seq_file *m, void *unused)
{
	struct mynvme_ctrl *ctrl = m->private;
	struct mynvme_stats *s = &ctrl->stats;

	seq_printf(m, "timeouts    %d\n", atomic_read(&s->timeouts));
	seq_printf(m, "found_in_cq %d\n", atomic_read(&s->found_in_cq));
	seq_printf(m, "aborts      %d\n", atomic_read(&s->aborts));
	seq_printf(m, "resets      %d\n", atomic_read(&s->resets));
	seq_printf(m, "requeued    %d\n", atomic_read(&s->requeued));
	seq_printf(m, "failed      %d\n", atomic_read(&s->failed));
	return 0;
}
DEFINE_SHOW_ATTRIBUTE(stats);

/* Every I/O command goes through here, so that it can get lost. */
void mynvme_submit_io(struct mynvme_queue *q, const struct nvme_command *cmd)
{
	if (atomic_dec_if_positive(&q->ctrl->drop) >= 0)
		return;
	mynvme_submit(q, cmd);
}

bool mynvme_lose_irq(struct mynvme_ctrl *ctrl)
{
	return atomic_dec_if_positive(&ctrl->noirq) >= 0;
}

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
	debugfs_create_file("stats", 0400, ctrl->dir, ctrl, &stats_fops);
	debugfs_create_atomic_t("drop", 0600, ctrl->dir, &ctrl->drop);
	debugfs_create_atomic_t("noirq", 0600, ctrl->dir, &ctrl->noirq);
	debugfs_create_bool("gone", 0600, ctrl->dir, &ctrl->gone);
	ctrl->armed = true;
}

void mynvme_debugfs_remove(struct mynvme_ctrl *ctrl)
{
	debugfs_remove(ctrl->dir);
}
