import os, sys
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "../../../../tools"))
from draw import *

f = Fig(1200, 660, "客户机写一个字节到“串口”，走过的路", "nVHE 的情形：宿主内核在 EL1，EL2 里只有一小段切换代码（VHE 下 ②③ 合在宿主内核里）")
lanes = (("客户机 (EL1)", BLUE, 165), ("EL2", ORANGE, 415), ("宿主内核 KVM", PURPLE, 705), ("你的程序 (EL0)", GREEN, 1020))
for name, color, x in lanes:
    f.box(x - 115, 92, 230, 36, name, color, size=15, bold=True)
    f.line([(x, 128), (x, 548)], LINE, 1.4, dash="4 5")


def msg(x1, x2, y, text, color):
    f.arrow(x1, y, x2, y, color)
    f.text((x1 + x2) / 2, y - 9, text, 13, INK, "middle")


msg(1020, 705, 168, "① ioctl(KVM_RUN)", GREEN)
msg(705, 415, 206, "② hvc：请切过去", PURPLE)
msg(415, 165, 244, "③ 装好客户机寄存器，eret", ORANGE)
f.box(60, 262, 210, 40, "strb w3, [x1]", BLUE, size=14, mono=True)
msg(165, 415, 342, "④ stage-2 缺页，陷入", RED)
msg(415, 705, 382, "⑤ 保存客户机，切回宿主", ORANGE)
f.box(590, 398, 230, 48, "这地址没有内存：是设备", PURPLE, size=13)
msg(705, 1020, 488, "⑥ KVM_RUN 返回，exit_reason = MMIO", PURPLE)
f.box(905, 500, 230, 40, "write(1, data, 1)", GREEN, size=14, mono=True)
f.text(600, 578, "然后回到 ①，内核先把这条指令跳过去，客户机从下一条继续", 14, INK, "middle")
f.footer("打印一个字节 = 一次完整的往返。virtio 存在的理由就是把这种往返变少")
f.save(__file__, "ch29_kvmexit")
