import _common  # noqa: F401
from draw import *

f = Fig(1200, 560, "标志立好了，什么时候真的换人？", "唤醒只是置位 need_resched；真正调用 schedule() 要等下一个抢占点。四种抢占模型差在哪里允许换")

heads = ["cond_resched()\n显式让出点", "中断返回\n回到内核代码时", "preempt_enable()\n放掉锁时", "返回用户态\n系统调用、中断之后"]
models = [("PREEMPT_NONE", ["有", "—", "—", "有"], "吞吐优先"),
          ("PREEMPT_VOLUNTARY", ["更多", "—", "—", "有"], "桌面旧选择"),
          ("PREEMPT（full）", ["用不着", "立刻", "立刻", "有"], "本书内核"),
          ("PREEMPT_LAZY", ["用不着", "只认紧急的", "只认紧急的", "有"], "实时任务照旧立刻")]
x0, w = 270, 182
for i, h in enumerate(heads):
    a, b = h.split("\n")
    f.rect(x0 + i * w, 96, w - 8, 56, PALE[PURPLE], rx=8)
    f.text(x0 + i * w + (w - 8) / 2, 120, a, 14, INK, "middle", bold=True, mono=i in (0, 2))
    f.text(x0 + i * w + (w - 8) / 2, 141, b, 13, SOFT, "middle")
f.text(x0 + 4 * w + 8, 130, "", 12)
for j, (name, cells, note) in enumerate(models):
    y = 166 + j * 62
    f.text(36, y + 25, name, 15, INK, bold=True)
    f.text(36, y + 46, note, 13, SOFT)
    for i, c in enumerate(cells):
        color = GRAY if c in ("—", "用不着") else GOLD if c.startswith("只认") else GREEN
        f.box(x0 + i * w, y, w - 8, 52, c, color, size=15)
f.text(36, 440, "“只认紧急的”：普通任务之间只置 TIF_NEED_RESCHED_LAZY，内核代码里不打断；下一个时钟节拍还没换，就升级成紧急。", 14, INK)

f.footer("抢占模型不改变调度器挑谁，只改变“挑好之后多快换上去”。")
f.save(__file__, "ch19_preempt")
