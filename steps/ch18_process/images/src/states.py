import _common  # noqa: F401
from draw import *

f = Fig(1200, 680, "一个任务能待在哪些状态",
        "方框里的字母是 ps 和 /proc/PID/status 里看到的那个")


def state(x, y, w, letter, name, what, color):
    f.rect(x, y, w, 76, PALE[color], color, rx=10)
    f.circle(x + 30, y + 38, 18, color, label=letter, size=17)
    f.text(x + 58, y + 32, name, 14, bold=True, fit=w - 64)
    f.text(x + 58, y + 56, what, 13, SOFT, fit=w - 64)


state(40, 110, 290, "R", "TASK_RUNNING", "在 CPU 上，或排队等 CPU", GREEN)
state(460, 110, 300, "S", "TASK_INTERRUPTIBLE", "睡眠，任何信号都能叫醒", PURPLE)
state(460, 208, 300, "D", "TASK_UNINTERRUPTIBLE", "睡眠，信号叫不醒", RED)
state(460, 306, 300, "D", "TASK_KILLABLE", "睡眠，只有致命信号能叫醒", GOLD)
state(460, 404, 300, "I", "TASK_IDLE", "内核线程闲着，不算负载", GRAY)
state(40, 306, 290, "T", "__TASK_STOPPED", "Ctrl-Z 或 SIGSTOP", GRAY)
state(860, 110, 300, "Z", "EXIT_ZOMBIE", "死了，等父进程 wait()", RED)
state(860, 306, 300, "X", "EXIT_DEAD", "正在释放，一般看不到", GRAY)

f.arrow(332, 134, 458, 134, PURPLE, "schedule()")
f.arrow(458, 166, 332, 166, GREEN, "唤醒", dy=18)
for y in (246, 344, 442):
    f.line([(410, 148), (410, y), (458, y)], SOFT, head=True)
f.line([(160, 188), (160, 304)], SOFT, head=True)
f.text(152, 250, "停止", 13, SOFT, "end")
f.line([(210, 304), (210, 188)], GREEN, head=True)
f.text(218, 250, "SIGCONT", 13, GREEN, mono=True)

f.line([(185, 108), (185, 92), (1010, 92), (1010, 108)], RED, head=True)
f.text(810, 86, "do_exit()", 13, RED, "middle", mono=True)
f.arrow(1010, 188, 1010, 304, SOFT, "wait()")

f.panel(40, 520, 1120, 70, "", GOLD)
f.text(60, 550, "状态分两个字段：__state 记“在跑还是在睡”，exit_state 记“死到哪一步”", 15)
f.text(60, 576, "等在 D 里太久（默认 120 秒），hung task 检测器会报警；KILLABLE 和 IDLE 不报", 15)
f.footer("kill -9 杀不掉的进程，多半在 D 里：信号已记下，要等它自己醒来")
f.save(__file__, "ch18_states")
