import os
import sys
d = os.path.abspath(__file__)
while not os.path.isdir(os.path.join(d, "tools")):
    d = os.path.dirname(d)
sys.path.insert(0, os.path.join(d, "tools"))
from draw import *

f = Fig(1200, 800, "mynvme: the queues live in host memory, not in the device",
        "solid: written and tested (steps 1-3)    dashed grey: planned (steps 4-10)")


def planned(x, y, w, h, label, size=14):
    f.rect(x, y, w, h, WHITE, GRAY, rx=8, sw=1.4, dash="6 4")
    f.text(x + w / 2, y + h / 2 + size * 0.36, label, size, SOFT, "middle", fit=w - 10)


f.panel(32, 88, 1136, 92, "", BLUE)
f.text(52, 140, "userspace", 16, BLUE, bold=True)
f.box(180, 110, 420, 48, "debugfs: info, admin_cmd (cat / echo)", BLUE)
planned(700, 110, 240, 48, "fio, mkfs.ext4 (step 10)")

f.panel(32, 198, 620, 244, "", PURPLE)
f.text(52, 224, "kernel: mynvme.ko", 16, PURPLE, bold=True)
planned(52, 238, 580, 40, "blk-mq, gendisk /dev/... (step 6)")
f.box(52, 296, 180, 52, "debugfs.c", PURPLE, mono=True)
planned(252, 296, 180, 52, "io.c (step 6)")
f.box(452, 296, 180, 52, "admin.c", PURPLE, "one command at a time", mono=True)
f.box(52, 368, 180, 56, "pci.c", PURPLE, "probe / remove, BAR0", mono=True)
f.box(252, 368, 180, 56, "ctrl.c", PURPLE, "disable / enable", mono=True)
f.box(452, 368, 180, 56, "queue.c", PURPLE, "submit / poll", mono=True)
f.arrow(330, 158, 142, 294, BLUE)

f.panel(740, 198, 428, 244, "host memory (RAM)", GREEN)
for y, name in ((252, "admin SQ"), (316, "admin CQ")):
    f.text(760, y + 27, name, 14, INK)
    f.cells(860, y, 34, 42, ["", "", "", "", "", "", "", ""], GREEN)
f.text(1004, 312, "32 entries each (8 drawn)", 12, SOFT, "middle")
planned(760, 376, 372, 44, "I/O SQ + CQ, one pair per CPU (steps 5, 7)", 13)
f.line([(632, 396), (692, 396), (692, 290), (856, 290)], PURPLE, head=True, tail=True)
f.text(696, 276, "load / store", 13, PURPLE, "middle")

f.panel(32, 528, 1136, 172, "", ORANGE)
f.text(52, 684, "QEMU NVMe controller (-device nvme)", 16, ORANGE, bold=True)
f.box(52, 550, 330, 72, "registers in BAR0", ORANGE, "CAP VS CC CSTS AQA ASQ ACQ")
f.box(432, 550, 210, 72, "doorbells", ORANGE, "BAR0 + 0x1000")
f.box(760, 550, 210, 72, "command engine", ORANGE, "DMA master")
planned(1000, 550, 150, 72, "disk.img (step 5)", 13)

f.arrow(142, 424, 142, 546, PURPLE)
f.line([(330, 424), (330, 486), (142, 486)], PURPLE)
f.text(154, 468, "① MMIO: configure", 14, INK)
f.arrow(537, 424, 537, 546, PURPLE)
f.text(547, 486, "② doorbell:", 14, INK)
f.text(547, 506, "“new work”", 14, INK)
f.arrow(865, 546, 865, 446, ORANGE, both=True)
f.text(877, 486, "③ DMA: device reads SQ,", 14, INK)
f.text(877, 506, "writes CQ", 14, INK)

f.footer("The driver rings a doorbell; the device then fetches the command from RAM by itself")
f.save(__file__, "arch")
