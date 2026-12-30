import os, sys
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "../../../../tools"))
from draw import *

f = Fig(1200, 560, "火焰图怎么读", "示意图：一格是一个函数，下面的函数调用上面的函数，宽度是样本的份额")
X, W, Y = 60, 1080, 390
def bar(level, a, b, name, color):
    f.box(X + W * a / 100, Y - level * 32, W * (b - a) / 100 - 2, 29, name, color, mono=True, size=13)

bar(0, 0, 100, "all", GRAY)
bar(1, 0, 100, "load", BLUE)
bar(2, 0, 100, "main", BLUE)
bar(3, 0, 100, "__libc_write", BLUE)
bar(4, 2, 78, "el0_svc", PURPLE)
bar(5, 3, 74, "vfs_write", PURPLE)
bar(6, 4, 72, "hot_write", PURPLE)
bar(7, 5, 68, "record_describe", RED)
bar(8, 5, 64, "scnprintf", RED)
f.text(X + W * 0.80, Y - 4 * 32 + 6, "右边露出的部分：", 14, BLUE)
f.text(X + W * 0.80, Y - 4 * 32 + 28, "进出内核的开销", 14, BLUE)
f.text(X + W * 0.37, 92, "宽的一整座塔都在 record_describe 上面：问题在它", 15, RED, "middle")
f.text(W * 0.80 + X, 130, "纵向：调用深度", 14, SOFT)
f.text(W * 0.80 + X, 152, "不是时间先后", 14, SOFT)
f.arrow(X + 4, 456, X + 320, 456, GRAY, both=True)
f.text(X + 338, 461, "横向：同一层按名字排序，不是时间轴；只比宽度", 14, SOFT)
f.footer("先找宽的格子，再往上看时间分给了谁；窄而高的塔再深也不费时间")
f.save(__file__, "ch25_flame")
