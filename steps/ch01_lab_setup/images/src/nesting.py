import os
import sys
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "..", "..", "tools"))
from draw import *

f = Fig(1200, 620, "谁装在谁里面", "四层套娃；唯一穿过虚拟机墙的文件通道是共享目录")
f.rect(32, 96, 1136, 440, PALE[GRAY], GRAY, rx=16)
f.text(52, 124, "主机：Ubuntu 24.04（x86_64 或 ARM64）", 15, INK, bold=True)
f.rect(400, 140, 748, 376, PALE[ORANGE], ORANGE, rx=14)
f.text(420, 168, "QEMU：主机上的一个普通进程，假装成一台 ARM64 电脑", 15, INK, bold=True)
f.rect(430, 184, 690, 312, PALE[PURPLE], PURPLE, rx=12)
f.text(450, 212, "客户机内核 6.18.71（你编的 Image）", 15, PURPLE, bold=True)
f.rect(462, 232, 626, 170, PALE[BLUE], BLUE, rx=10)
f.text(482, 260, "客户机用户态（来自 initramfs，全部在内存里）", 15, BLUE, bold=True)
for i, (s, sub) in enumerate((("/init", "PID 1"), ("sh", "你的命令行"), ("/mnt", "共享目录"))):
    f.box(490 + 200 * i, 290, 170, 80, s, GREEN if s == "/mnt" else BLUE, sub=sub, mono=True)
f.text(775, 446, "虚拟硬件：CPU、内存、串口 ttyAMA0、virtio-9p", 14, INK, "middle")
f.text(775, 470, "全是 QEMU 用软件做出来的", 13, SOFT, "middle")

# the folder on the host
f.raw(f'<path d="M80 300 h70 l18 20 h150 v110 h-238 z" fill="{PALE[GREEN]}" stroke="{GREEN}" stroke-width="2.4"/>')
f.text(199, 362, "主机上的一个目录", 15, INK, "middle", bold=True)
f.text(199, 390, "env/vm shell <dir>", 13, SOFT, "middle", mono=True)
f.line([(318, 386), (975, 386), (975, 372)], GREEN, 3, dash="8 6", head=True, tail=True)
f.rect(892, 290, 170, 80, "none", GREEN, rx=8, sw=2.6)
f.text(200, 236, "键盘和屏幕", 14, INK, "middle")
f.arrow(200, 246, 396, 246, ORANGE, "接到虚拟串口")
f.footer("客户机 panic，死的只是 QEMU 这个进程；你的文件还在主机上")
f.save(__file__, "ch01_nesting")
