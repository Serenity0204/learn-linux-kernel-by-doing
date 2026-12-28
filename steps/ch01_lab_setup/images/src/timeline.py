import os
import sys
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "..", "..", "tools"))
from draw import *

f = Fig(1200, 545, "从按下回车到出现命令行，不到一秒", "刻度是客户机内核日志的时间戳（本环境一次实测；时钟初始化前的日志都记为 0）")
X = lambda t: 250 + t * 1500
# who is running
f.rect(40, 250, 170, 70, PALE[ORANGE], ORANGE, rx=8)
f.text(125, 280, "QEMU 装载", 14, INK, "middle", bold=True)
f.text(125, 303, "Image/initrd/DTB", 12, SOFT, "middle", mono=True)
f.arrow(212, 285, 246, 285, ORANGE)
f.rect(X(0), 250, X(0.558) - X(0), 70, PALE[PURPLE], PURPLE, rx=6)
f.text(X(0.17), 292, "内核初始化（内核态）", 15, INK, "middle", bold=True)
f.rect(X(0.558), 250, 70, 70, PALE[BLUE], BLUE, rx=6)
f.text(X(0.558) + 35, 292, "/init", 15, INK, "middle", mono=True)
for i in range(7):
    t = i / 10
    f.line([(X(t), 320), (X(t), 330)], GRAY, 2)
    f.text(X(t), 350, f"{t:.1f} s", 12, SOFT, "middle", mono=True)
# events: (time, label, sub, level, text_x)
for t, a, b, up, tx in ((0.0, "Booting Linux", "head.S 进了 start_kernel", True, 300),
                        (0.080, "SMP: 2 processors", "第二个 CPU 上线", True, 480),
                        (0.263, "console enabled", "串口控制台就位", True, 660),
                        (0.336, "Unpacking initramfs", "开始解包根文件系统", False, 640),
                        (0.441, "Freeing initrd memory", "解包完，压缩包可以扔了", True, 880),
                        (0.558, "Run /init", "内核线程变成用户进程", False, 1040)):
    x = X(t)
    y = 170 if up else 420
    f.circle(x, 250 if up else 320, 6, PURPLE)
    f.line([(x, 250 if up else 320), (x, 236 if up else 372), (tx, 200 if up else 390)], GRAY, 1.5)
    f.text(tx, y - (20 if up else 0), a, 13, INK, "middle", mono=True)
    f.text(tx, y + (0 if up else 22), b, 13, SOFT, "middle")
f.footer("出问题时先看日志停在哪一段：没有任何输出、panic、还是停在 Run /init 之后")
f.save(__file__, "ch01_timeline")
