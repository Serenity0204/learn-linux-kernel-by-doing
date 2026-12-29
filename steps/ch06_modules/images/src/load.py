import os, sys
sys.path.insert(0, os.path.join(os.path.dirname(__file__), "../../../../tools"))
from draw import *

f = Fig(1200, 720, "load_module() 的关卡：报什么错，就停在哪一关", "kernel/module/main.c，从上到下。左边是做的事，右边是失败时你看到的")
f.text(72, 104, "顺序", 13, SOFT, "middle")
f.text(330, 104, "这一关做什么", 13, SOFT, "middle")
f.text(874, 104, "失败时（insmod 的话 ＋ dmesg）", 13, SOFT, "middle")
rows = [
    ("读进内存，查签名", "Key was rejected by service", "强制时：Loading of … is rejected；被改过：没有日志"),
    ("查 ELF 头，查黑名单", "Operation not permitted", "Module … is blacklisted"),
    ("查 module_layout 的 CRC 和 vermagic", "invalid module format", "version magic … should be …，也可能没有日志"),
    ("查重名，分配内存，搬进去，记 taint", "File exists", "同名模块已经在了"),
    ("解析符号：找地址，比 CRC，查名字空间", "unknown symbol in module", "Unknown symbol X (err -2／-22)"),
    ("重定位，设置页的只读／可执行权限", "invalid module format", "架构代码拒绝某种重定位"),
    ("解析参数（此时 init 还没运行）", "Invalid argument", "`0' invalid for parameter `scale'"),
    ("建 sysfs 目录，调用 init()", "init 返回的那个错误码", "模块自己的日志；随后整个撤销"),
]
f.line([(72, 122), (72, 612)], GRAY, sw=4)
for i, (what, user, log) in enumerate(rows):
    y = 118 + i * 63
    f.circle(72, y + 26, 16, PURPLE, label=str(i + 1))
    f.rect(104, y, 452, 52, PALE[PURPLE], PURPLE)
    f.text(120, y + 32, what, 15, fit=430)
    f.arrow(560, y + 26, 600, y + 26, RED)
    f.rect(604, y, 540, 52, WHITE, RED, sw=1.3)
    f.text(620, y + 22, user, 14, RED, bold=True, fit=515)
    f.text(620, y + 43, log, 13, SOFT, fit=515)

f.footer("insmod 只给你一个错误码；原因要到 dmesg 里找。dmesg 什么都没说，也是线索")
f.save(__file__, "ch06_load")
