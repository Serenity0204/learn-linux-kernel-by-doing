from _common import *

f = Fig(1200, 620, "顺着指针走：从一个寄存器查到三个线程", "lab 26/1 的镜像：崩溃的、释放对象的、等锁的")
f.box(32, 110, 270, 76, "lkd_audit（pid 234）", RED, "崩在 lkd_audit_one", 16, bold=True)
f.text(167, 214, "x19 = 0xffff0000028d4000", 14, INK, "middle", mono=True)
f.arrow(167, 228, 167, 272, INK)

f.rect(32, 276, 560, 98, WHITE, RED, rx=8, shadow=True)
f.text(48, 302, "这个对象：全是 0x6b（已经释放）", 14, RED, bold=True)
f.cells(48, 316, 74, 40, ["node", "node", "id", "ops"], RED, 13)
f.cells(344, 316, 116, 40, ["alloc", "free"], GOLD, 13)
f.text(402, 306, "对象后面的记录", 13, GOLD, "middle")
f.arrow(518, 356, 518, 430, GOLD)
f.text(524, 402, "pid=235, addr=lkd_expire_one", 13, INK, mono=True)

f.box(390, 434, 270, 76, "lkd_expire（pid 235）", PURPLE, "D 状态：wait_for_completion", 16, bold=True)
f.box(850, 270, 318, 110, "store.lock（mutex）", GOLD, "owner 指向 pid 235 的 task_struct", 16, bold=True)
f.arrow(850, 375, 662, 450, PURPLE)
f.text(766, 434, "owner", 13, PURPLE, "middle", mono=True)
f.box(850, 434, 318, 76, "lkd_stats（pid 236）", GRAY, "D 状态：mutex_lock", 16, bold=True)
f.arrow(1009, 434, 1009, 384, GRAY, "wait_list", mono=True)
f.box(380, 110, 788, 76, "没有任何一条日志提到 pid 235 和 236", GRAY, "它们只能从内存里找出来", 16)
f.footer("每一步都是“读出一个指针，问它指向什么”：寄存器 → 对象 → 记录 → 任务 → 锁 → 等待者")
f.save(__file__, "ch26_chain")
