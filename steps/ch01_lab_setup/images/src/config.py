import os
import sys
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "..", "..", "tools"))
from draw import *

f = Fig(1200, 620, "配置选项决定哪些代码被编进去", "开关拨好了，.config 记下结果，Makefile 照着挑文件")
f.panel(32, 96, 340, 420, "配置片段（你想要的）", GOLD)
rows = (("CONFIG_PRINTK", True), ("CONFIG_NET", True), ("CONFIG_NET_9P", False), ("CONFIG_9P_FS", True))
for i, (name, on) in enumerate(rows):
    y = 160 + 70 * i
    f.text(52, y + 20, name, 14, mono=True)
    f.rect(270, y, 74, 30, GREEN if on else "#CBD5E1", rx=15)
    f.circle(329 if on else 285, y + 15, 12, WHITE)
f.text(52, 470, "9P_FS 依赖 NET_9P（depends on）", 13, RED)
f.text(52, 494, "这里故意没开 NET_9P", 13, SOFT)

# the .config sheet
f.raw(f'<path d="M430 120 h300 l40 40 v356 h-340 z" fill="{WHITE}" stroke="{PURPLE}" stroke-width="2" filter="url(#shadow)"/>')
f.raw(f'<path d="M730 120 v40 h40" fill="{PALE[PURPLE]}" stroke="{PURPLE}" stroke-width="2"/>')
f.text(452, 152, ".config（实际得到的）", 16, PURPLE, bold=True)
f.text(452, 206, "CONFIG_PRINTK=y", 14, mono=True)
f.text(452, 276, "CONFIG_NET=y", 14, mono=True)
f.text(452, 346, "# CONFIG_NET_9P is not set", 14, SOFT, mono=True)
f.rect(446, 392, 308, 46, PALE[RED], RED, rx=6, dash="6 4")
f.text(600, 421, "CONFIG_9P_FS 整行消失", 14, RED, "middle", bold=True)

f.text(988, 116, "编译出的目标文件", 15, INK, "middle", bold=True)
for y, name, ok in ((184, "kernel/printk/nbcon.o", True), (254, "net/socket.o", True), (324, "net/9p/*.o", False), (394, "fs/9p/*.o", False)):
    f.rect(850, y, 276, 44, PALE[GREEN] if ok else WHITE, GREEN if ok else RED, rx=6, dash=None if ok else "6 4")
    f.text(988, y + 27, name + ("" if ok else "  不编"), 14, INK if ok else RED, "middle", mono=True)
    f.arrow(774, y + 22, 846, y + 22, GREEN if ok else RED, dash=None if ok else "6 4")
    f.arrow(372, y - 9 if y > 390 else y - 9, 428, y + 17, GRAY)
f.footer("依赖不满足的选项会被悄悄丢掉，不报错。改完配置一定要回 .config 里确认")
f.save(__file__, "ch01_config")
