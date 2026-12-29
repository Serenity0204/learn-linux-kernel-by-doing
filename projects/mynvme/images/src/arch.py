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
            t("solid: written and tested (steps 1-7)    dashed grey: planned (steps 8-10)", "实线框：已写好并测过（第 1–7 步）　　灰色虚线框：计划中（第 8–10 步）"))


    def planned(x, y, w, h, label, size=14):
        f.rect(x, y, w, h, WHITE, GRAY, rx=8, sw=1.4, dash="6 4")
        f.text(x + w / 2, y + h / 2 + size * 0.36, label, size, SOFT, "middle", fit=w - 10)


    f.panel(32, 88, 1136, 92, "", BLUE)
    f.text(52, 140, t("userspace", "用户态"), 16, BLUE, bold=True)
    f.box(180, 110, 420, 48, t("debugfs: info, id, admin_cmd (cat / echo)", "debugfs：info、id、admin_cmd（cat / echo）"), BLUE)
    f.box(630, 110, 300, 48, t("dd, mkfs, mount: /dev/mynvme0n1", "dd、mkfs、mount：/dev/mynvme0n1"), BLUE)
    planned(950, 110, 200, 48, t("fio (step 10)", "fio（第 10 步）"))

    f.panel(32, 198, 620, 244, "", PURPLE)
    f.text(52, 224, t("kernel: mynvme.ko", "内核：mynvme.ko"), 16, PURPLE, bold=True)
    f.box(52, 238, 580, 40, t("blk-mq and the gendisk (block layer, not ours)", "blk-mq 与 gendisk（内核的块层，不是我们写的）"), GRAY, size=14)
    f.box(52, 296, 136, 52, "debugfs.c", PURPLE, mono=True, size=14)
    f.box(200, 296, 136, 52, "identify.c", PURPLE, mono=True, size=14)
    f.box(348, 296, 136, 52, "admin.c", PURPLE, mono=True, size=14)
    f.box(496, 296, 136, 52, "ioq.c", PURPLE, mono=True, size=14)
    f.box(52, 368, 112, 56, "pci.c", PURPLE, "probe", mono=True)
    f.box(169, 368, 112, 56, "ctrl.c", PURPLE, t("enable", "启停"), mono=True)
    f.box(286, 368, 112, 56, "queue.c", PURPLE, t("rings", "环"), mono=True)
    f.box(403, 368, 112, 56, "prp.c", PURPLE, "PRP", mono=True)
    f.box(520, 368, 112, 56, "io.c", PURPLE, t("requests", "请求"), mono=True)

    f.panel(740, 198, 428, 244, t("RAM: admin queues 32 deep, I/O 64", "主机内存：admin 队列 32 项，I/O 队列 64 项"), GREEN)
    for y, name in ((252, "admin SQ"), (306, "admin CQ"), (360, "I/O SQ"), (396, "I/O CQ")):
        f.text(760, y + 21, name, 14, INK)
        f.cells(860, y, 34, 30, ["", "", "", "", "", "", "", ""], GREEN)
    f.line([(632, 358), (692, 358), (692, 290), (856, 290)], PURPLE, head=True, tail=True)
    f.text(696, 276, t("load / store", "读写内存"), 13, PURPLE, "middle")

    f.panel(32, 528, 1136, 172, "", ORANGE)
    f.text(52, 684, t("QEMU NVMe controller (-device nvme)", "QEMU 的 NVMe 控制器（-device nvme）"), 16, ORANGE, bold=True)
    f.box(52, 550, 330, 72, t("registers in BAR0", "BAR0 里的寄存器"), ORANGE, "CAP VS CC CSTS AQA ASQ ACQ")
    f.box(432, 550, 210, 72, t("doorbells", "doorbell（门铃）"), ORANGE, "BAR0 + 0x1000")
    f.box(760, 550, 210, 72, t("command engine", "命令引擎"), ORANGE, t("DMA master", "自己发起 DMA"))
    f.box(1000, 550, 150, 72, "disk.img", ORANGE, t("128 MiB", "128 MiB"), size=14)

    f.arrow(142, 424, 142, 546, PURPLE)
    f.line([(330, 424), (330, 486), (142, 486)], PURPLE)
    f.text(154, 468, t("① MMIO: configure", "① MMIO：配置控制器"), 14, INK)
    f.arrow(537, 424, 537, 546, PURPLE)
    f.text(547, 486, t("② doorbell:", "② 敲门铃："), 14, INK)
    f.text(547, 506, t("“new work”", "“有新命令”"), 14, INK)
    f.arrow(865, 546, 865, 446, ORANGE, both=True)
    f.text(702, 486, t("④ MSI-X: done", "④ MSI-X：做完了"), 14, INK)
    f.line([(780, 548), (780, 510), (690, 510), (690, 446)], ORANGE, head=True)
    f.text(877, 486, t("③ DMA: device reads SQ,", "③ DMA：设备自己读 SQ、"), 14, INK)
    f.text(877, 506, t("writes CQ", "写 CQ"), 14, INK)

    f.footer(t("The driver rings a doorbell; the device fetches the command from RAM and interrupts when done", "驱动只敲门铃；设备自己从内存里取命令，做完发中断"))
    f.save(__file__, out)


draw("arch", lambda en, zh: en)        # README.md (GitHub)
draw("arch_zh", lambda en, zh: zh)     # README.zh.md (the website)
