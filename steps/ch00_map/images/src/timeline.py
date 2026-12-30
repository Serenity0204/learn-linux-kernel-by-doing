import _common  # noqa: F401
from draw import *

f = Fig(1200, 540, "谁在什么时候干活：CPU 1 不等盘",
        "按第 4 节的记录画的示意图，长度不按比例")
for y, name, c in ((130, "readit（读文件的进程）", PURPLE), (230, "忙循环 sh", BLUE), (330, "NVMe 盘", ORANGE)):
    f.text(40, y + 29, name, 14, c, bold=True)
    f.line([(236, y + 48), (1168, y + 48)], LINE, 1.2)


def bar(x, y, w, a, color, dash=None):
    f.rect(x, y, w, 46, PALE[color], color, rx=8, dash=dash)
    if a:
        f.text(x + w / 2, y + 28, a, 13, INK, "middle", fit=w - 8)


bar(240, 130, 330, "系统调用 → ext4 → 驱动（2–7 站）", PURPLE)
bar(574, 130, 362, "D 状态：睡在页上，不占 CPU（9 站）", GRAY, "6 4")
bar(940, 130, 228, "拷贝、返回（12–13）", GREEN)
bar(574, 230, 196, "sh 运行", BLUE)
bar(774, 230, 106, "中断 10–11", RED)
bar(884, 230, 52, "sh", BLUE)
bar(470, 330, 300, "取命令、读介质、DMA（8 站）", ORANGE)
f.arrow(470, 180, 470, 326, ORANGE, "门铃")
f.arrow(770, 326, 770, 280, RED)
f.text(780, 310, "MSI-X 中断", 13, RED)
f.arrow(827, 228, 827, 182, RED)
f.text(837, 210, "唤醒", 13, RED)
f.arrow(240, 420, 1168, 420, SOFT)
f.text(704, 444, "时间", 13, SOFT, "middle")
f.footer("中断打断的是当时正在跑的 sh，不是发起 read() 的进程；唤醒之后还要等调度器切回来")
f.save(__file__, "ch00_timeline")
