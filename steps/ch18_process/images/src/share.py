import _common  # noqa: F401
from draw import *

f = Fig(1200, 660, "两种创建方式，指针指向哪里",
        "task_struct 里放的是指针：复制指针就是共享，复制指针指着的对象才是另一份")

parts = [("mm", "地址空间", "CLONE_VM"), ("files", "文件描述符表", "CLONE_FILES"),
         ("fs", "根目录、当前目录", "CLONE_FS"), ("sighand", "信号处理函数", "CLONE_SIGHAND"),
         ("signal", "进程级信号、退出状态", "CLONE_THREAD")]


def task(x, y, name, color):
    f.rect(x, y, 210, 250, PALE[color], color)
    f.text(x + 105, y + 28, name, 15, anchor="middle", bold=True)
    for i, (field, _, _) in enumerate(parts):
        f.rect(x + 16, y + 44 + i * 39, 178, 32, WHITE, color, rx=4, sw=1.2)
        f.text(x + 105, y + 65 + i * 39, field, 14, anchor="middle", mono=True)


# pthread_create: two tasks, one set of objects
f.text(300, 108, "pthread_create()：共享", 17, PURPLE, "middle", bold=True)
task(40, 126, "原来的线程", PURPLE)
task(350, 126, "新线程", BLUE)
for i, (field, what, flag) in enumerate(parts):
    y = 410 + i * 32
    f.rect(160, y, 280, 28, PALE[PURPLE], PURPLE, rx=4, sw=1.2)
    f.text(300, y + 19, what + "（1 份，计数 2）", 13, anchor="middle")
    f.text(52, y + 19, flag, 12, SOFT, mono=True)
f.arrow(145, 376, 190, 408, PURPLE)
f.arrow(455, 376, 410, 408, BLUE)

f.line([(600, 100), (600, 570)], LINE, dash="6 5")

f.text(900, 108, "fork()：各有一份", 17, GREEN, "middle", bold=True)
task(640, 126, "父进程", PURPLE)
task(950, 126, "子进程", GREEN)
for x, color, label in ((640, PURPLE, "父的"), (950, GREEN, "子的")):
    for i, (_, what, _) in enumerate(parts):
        y = 410 + i * 32
        f.rect(x, y, 210, 28, PALE[color], color, rx=4, sw=1.2)
        f.text(x + 105, y + 19, label + what, 13, anchor="middle", fit=200)
    f.arrow(x + 105, 376, x + 105, 408, color)
f.text(900, 430, "复制", 13, SOFT, "middle")
f.arrow(866, 440, 934, 440, SOFT)
f.footer("线程库传的就是左边这组 CLONE_* 标志；fork() 一个也不传")
f.save(__file__, "ch18_share")
