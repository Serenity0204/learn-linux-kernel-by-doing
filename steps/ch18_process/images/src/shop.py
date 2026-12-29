import _common  # noqa: F401
from draw import *

f = Fig(1200, 660, "fork 是开一家分店，建线程是在店里多招一个人",
        "内核里每个干活的人都有一份档案（task_struct）；区别只在他和别人合用哪些东西")

f.panel(32, 100, 540, 440, "本店（一个进程，两个线程）", PURPLE)
f.panel(628, 100, 540, 440, "分店（fork 出来的子进程）", GREEN)

# shared things of the first shop
f.text(302, 164, "全店合用", 14, SOFT, "middle")
for i, (a, b) in enumerate([("货架", "地址空间 mm"), ("钥匙柜", "打开的文件 files"), ("值班规则", "信号处理 sighand")]):
    f.box(52 + i * 172, 176, 160, 62, a, PURPLE, b)
for i, (name, tid) in enumerate([("店长", "线程组长 PID 70"), ("伙计", "线程 TID 71")]):
    x = 150 + i * 290
    f.person(x, 306, BLUE, 1.1)
    f.text(x, 378, name, 15, anchor="middle", bold=True)
    f.text(x, 398, tid, 13, SOFT, "middle")
    f.box(x - 105, 414, 210, 56, "自己的手和记事本", GRAY, "寄存器、内核栈、调度状态", 14)
    f.arrow(x, 290, x, 242, PURPLE)
f.text(302, 506, "getpid() 两人都答 70（tgid）", 15, anchor="middle", bold=True)

f.text(898, 164, "样样另有一套", 14, SOFT, "middle")
for i, (a, b) in enumerate([("货架（副本）", "写到哪页才复印"), ("钥匙柜（副本）", "开的是同一批柜子"), ("值班规则（副本）", "之后各改各的")]):
    f.box(648 + i * 172, 176, 160, 62, a, GREEN, b)
f.person(898, 306, BLUE, 1.1)
f.text(898, 378, "分店长", 15, anchor="middle", bold=True)
f.text(898, 398, "子进程 PID 72，父亲是 70", 13, SOFT, "middle")
f.box(793, 414, 210, 56, "自己的手和记事本", GRAY, "从同一句话接着做", 14)
f.arrow(898, 290, 898, 242, GREEN)
f.text(898, 506, "getpid() 答 72", 15, anchor="middle", bold=True)

f.arrow(574, 340, 626, 340, GREEN)
f.text(600, 322, "fork", 14, GREEN, "middle", mono=True)
f.footer("进程和线程是同一种东西：差别是创建时选了“合用”还是“另给一份”")
f.save(__file__, "ch18_shop")
