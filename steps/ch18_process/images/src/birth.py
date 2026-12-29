import _common  # noqa: F401
from draw import *

f = Fig(1200, 640, "fork() 调用一次，返回两次",
        "父进程在 kernel_clone() 里把子进程做好；子进程第一次被调度时从 ret_from_fork 开始")

f.text(40, 140, "父进程", 16, PURPLE, bold=True)
f.text(40, 370, "子进程", 16, GREEN, bold=True)
f.line([(130, 134), (1176, 134)], LINE, 2)
f.line([(130, 364), (1165, 364)], LINE, 2, dash="6 5")

steps = [(130, 130, "fork()", "用户态", BLUE), (275, 150, "dup_task_struct", "新档案、新内核栈", PURPLE),
         (440, 150, "copy_*", "按标志共享或复制", PURPLE), (605, 150, "copy_thread", "摆好返回现场", PURPLE),
         (770, 150, "挂上链表", "有了 PID，可见", PURPLE), (935, 152, "wake_up_new_task", "放进运行队列", PURPLE)]
for x, w, a, b, c in steps:
    f.box(x, 108, w, 58, a, c, b, 14, mono=a[0] in "fdcw")
for x in (260, 425, 590, 755, 920):
    f.arrow(x, 137, x + 15, 137, SOFT)
f.box(1100, 108, 76, 58, "返回", BLUE, "72", 14)
f.arrow(1087, 137, 1100, 137, SOFT)

f.line([(1005, 168), (1005, 240), (300, 240), (300, 334)], GREEN, 2.4, head=True)
f.text(660, 230, "子进程在队列里等 CPU；父子谁先跑没有保证", 14, GREEN, "middle")

for x, w, a, b, c in [(190, 220, "ret_from_fork", "汇编，arm64/entry.S", GREEN),
                      (450, 200, "schedule_tail", "做完切换的收尾", GREEN),
                      (690, 200, "ret_to_user", "从 pt_regs 恢复寄存器", GREEN),
                      (930, 200, "fork() 返回 0", "用户态，下一条指令", BLUE)]:
    f.box(x, 336, w, 58, a, c, b, 14, mono=True)
for x in (410, 650, 890):
    f.arrow(x, 365, x + 40, 365, SOFT)

f.panel(130, 430, 1036, 100, "copy_thread() 做的两件事", GOLD)
f.text(160, 488, "把父进程的 pt_regs 整个抄到子进程内核栈顶，只把 x0 改成 0：这就是“子进程返回 0”", 15)
f.text(160, 514, "把子进程的 cpu_context.pc 设成 ret_from_fork、sp 指向这份 pt_regs：切换到它时从那里开始", 15)
f.footer("子进程没有“执行过” fork()：它的返回现场是照着父进程的抄出来的")
f.save(__file__, "ch18_birth")
