import _common  # noqa: F401
from draw import *

f = Fig(1200, 690, "一份 oops，从上往下读六块", "左边是本章虚拟机里的真实输出（有删节），右边是每一块回答的问题")

rows = [
    (RED, "① 标题", "出了什么事、访问哪个地址", [
        "Unable to handle kernel access to user memory outside",
        "uaccess routines at virtual address 0000000000000018"]),
    (ORANGE, "② 异常原因", "硬件怎么说：读还是写、哪种缺页", [
        "ESR = 0x0000000096000044",
        "  FSC = 0x04: level 0 translation fault",
        "  CM = 0, WnR = 1, ...",
        "[0000000000000018] pgd=..., pmd=0000000000000000"]),
    (GRAY, "③ 现场", "第几次事故、哪个 CPU、哪个进程、污染标记", [
        "Internal error: Oops: 0000000096000044 [#1]  SMP",
        "CPU: 1 UID: 0 PID: 82 Comm: sh Tainted: G  O  6.18.71"]),
    (PURPLE, "④ 寄存器", "停在哪条指令、手里拿着什么值", [
        "pc : demo_store.constprop.0+0xc/0x20 [oopsdemo]",
        "lr : crash_write+0x44/0x90 [oopsdemo]",
        "x2 : ffff800081fdbc38 x1 : 000000000000002a x0 : 0000000000000000"]),
    (BLUE, "⑤ 调用链", "怎么走到这里的（叶子函数的调用者看 lr）", [
        "demo_store.constprop.0+0xc/0x20 [oopsdemo] (P)",
        "full_proxy_write+0x70/0xb0",
        "vfs_write+0xc8/0x2c0"]),
    (GREEN, "⑥ 机器码", "括号里是出错的那条指令", [
        "Code: ffff8000 aa1e03e9 d503201f 52800541 (b9001801)"]),
]
y = 88
for color, name, ask, lines in rows:
    h = max(len(lines) * 21 + 14, 58)
    f.rect(32, y, 724, h, "#0F172A", rx=8)
    f.rect(32, y, 8, h, color, rx=3)
    for i, s in enumerate(lines):
        f.text(56, y + 24 + i * 21, s, 13, "#E2E8F0", mono=True, fit=692)
    f.line([(760, y + h / 2), (796, y + h / 2)], color, head=True)
    f.rect(802, y, 366, h, PALE[color], color)
    f.text(818, y + h / 2 - 4, name, 16, color, bold=True)
    f.text(818, y + h / 2 + 19, ask, 13, INK, fit=344)
    y += h + 8
f.footer("地址 0x18 + x0 = 0：一个空指针，加上结构体里偏移 24 的成员")
f.save(__file__, "ch24_anatomy")
