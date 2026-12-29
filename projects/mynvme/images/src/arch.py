import os
import sys
d = os.path.abspath(__file__)
while not os.path.isdir(os.path.join(d, "tools")):
    d = os.path.dirname(d)
sys.path.insert(0, os.path.join(d, "tools"))
from draw import *


def draw(out, t):
    """The figure in one language; t(english, chinese) picks the string."""
    f = Fig(1200, 800, t("mynvme: the queues live in host memory, not in the device", "mynvme：队列放在主机内存里，不在设备里"),
            t("solid: written and tested (steps 1-3)    dashed grey: planned (steps 4-10)", "实线框：已写好并测过（第 1–3 步）　　灰色虚线框：计划中（第 4–10 步）"))


    def planned(x, y, w, h, label, size=14):
        f.rect(x, y, w, h, WHITE, GRAY, rx=8, sw=1.4, dash="6 4")
        f.text(x + w / 2, y + h / 2 + size * 0.36, label, size, SOFT, "middle", fit=w - 10)


    f.panel(32, 88, 1136, 92, "", BLUE)
    f.text(52, 140, t("userspace", "用户态"), 16, BLUE, bold=True)
    f.box(180, 110, 420, 48, t("debugfs: info, admin_cmd (cat / echo)", "debugfs：info、admin_cmd（cat / echo）"), BLUE)
    planned(700, 110, 240, 48, t("fio, mkfs.ext4 (step 10)", "fio、mkfs.ext4（第 10 步）"))

    f.panel(32, 198, 620, 244, "", PURPLE)
    f.text(52, 224, t("kernel: mynvme.ko", "内核：mynvme.ko"), 16, PURPLE, bold=True)
    planned(52, 238, 580, 40, t("blk-mq, gendisk /dev/... (step 6)", "blk-mq、gendisk /dev/...（第 6 步）"))
    f.box(52, 296, 180, 52, "debugfs.c", PURPLE, mono=True)
    planned(252, 296, 180, 52, t("io.c (step 6)", "io.c（第 6 步）"))
    f.box(452, 296, 180, 52, "admin.c", PURPLE, t("one command at a time", "一次一条命令"), mono=True)
    f.box(52, 368, 180, 56, "pci.c", PURPLE, t("probe / remove, BAR0", "probe / remove、BAR0"), mono=True)
    f.box(252, 368, 180, 56, "ctrl.c", PURPLE, t("disable / enable", "停用 / 启用"), mono=True)
    f.box(452, 368, 180, 56, "queue.c", PURPLE, t("submit / poll", "提交 / 轮询"), mono=True)
    f.arrow(330, 158, 142, 294, BLUE)

    f.panel(740, 198, 428, 244, t("host memory (RAM)", "主机内存（RAM）"), GREEN)
    for y, name in ((252, "admin SQ"), (316, "admin CQ")):
        f.text(760, y + 27, name, 14, INK)
        f.cells(860, y, 34, 42, ["", "", "", "", "", "", "", ""], GREEN)
    f.text(1004, 312, t("32 entries each (8 drawn)", "各 32 项（图里画 8 项）"), 12, SOFT, "middle")
    planned(760, 376, 372, 44, t("I/O SQ + CQ, one pair per CPU (steps 5, 7)", "I/O SQ + CQ，每个 CPU 一对（第 5、7 步）"), 13)
    f.line([(632, 396), (692, 396), (692, 290), (856, 290)], PURPLE, head=True, tail=True)
    f.text(696, 276, t("load / store", "读写内存"), 13, PURPLE, "middle")

    f.panel(32, 528, 1136, 172, "", ORANGE)
    f.text(52, 684, t("QEMU NVMe controller (-device nvme)", "QEMU 的 NVMe 控制器（-device nvme）"), 16, ORANGE, bold=True)
    f.box(52, 550, 330, 72, t("registers in BAR0", "BAR0 里的寄存器"), ORANGE, "CAP VS CC CSTS AQA ASQ ACQ")
    f.box(432, 550, 210, 72, t("doorbells", "doorbell（门铃）"), ORANGE, "BAR0 + 0x1000")
    f.box(760, 550, 210, 72, t("command engine", "命令引擎"), ORANGE, t("DMA master", "自己发起 DMA"))
    planned(1000, 550, 150, 72, t("disk.img (step 5)", "disk.img（第 5 步）"), 13)

    f.arrow(142, 424, 142, 546, PURPLE)
    f.line([(330, 424), (330, 486), (142, 486)], PURPLE)
    f.text(154, 468, t("① MMIO: configure", "① MMIO：配置控制器"), 14, INK)
    f.arrow(537, 424, 537, 546, PURPLE)
    f.text(547, 486, t("② doorbell:", "② 敲门铃："), 14, INK)
    f.text(547, 506, t("“new work”", "“有新命令”"), 14, INK)
    f.arrow(865, 546, 865, 446, ORANGE, both=True)
    f.text(877, 486, t("③ DMA: device reads SQ,", "③ DMA：设备自己读 SQ、"), 14, INK)
    f.text(877, 506, t("writes CQ", "写 CQ"), 14, INK)

    f.footer(t("The driver rings a doorbell; the device then fetches the command from RAM by itself", "驱动只敲门铃；命令由设备自己从内存里取走"))
    f.save(__file__, out)


draw("arch", lambda en, zh: en)        # README.md (GitHub)
draw("arch_zh", lambda en, zh: zh)     # README.zh.md (the website)
