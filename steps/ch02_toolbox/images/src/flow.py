import _common  # noqa: F401
from draw import *

f = Fig(1200, 640, "一个补丁从你的电脑走到发行版", "往下是时间；评审意见会把它打回第一步，这很正常")
cols = [(130, "你", BLUE), (380, "邮件列表与评审人", ORANGE), (640, "子系统维护者的树", PURPLE), (880, "linux-next", GRAY), (1080, "Linus 的主线", GREEN)]
for x, name, c in cols:
    f.box(x - 100 if x < 1000 else x - 80, 92, 200 if x < 1000 else 160, 36, name, c, size=14)
    f.line([(x, 130), (x, 520)], c, 1.6, dash="4 6")


def msg(y, a, b, text, color, dash=None):
    xa, xb = cols[a][0], cols[b][0]
    f.arrow(xa, y, xb + (-4 if xb > xa else 4), y, color, dash=dash)
    f.text((xa + xb) / 2, y - 9, text, 13, color, "middle", fit=abs(xb - xa) + 20)


f.box(40, 144, 180, 34, "提交、checkpatch、测试", BLUE, size=13)
msg(214, 0, 1, "v1：cover + 补丁", BLUE)
msg(258, 1, 0, "回信：这里要改", RED, "6 4")
f.box(40, 276, 180, 34, "rebase，合进原提交", BLUE, size=13)
msg(346, 0, 1, "v2：附改动记录", BLUE)
msg(390, 1, 2, "Reviewed-by，维护者收下", GREEN)
msg(430, 2, 3, "每天合进来测冲突", GRAY, "6 4")
msg(474, 2, 4, "合并窗口里发 pull request", GREEN)
f.text(1080, 500, "两周窗口，然后只收修复", 13, SOFT, "middle")
f.text(640, 540, "主线发版之后，带 Fixes / Cc: stable 标签的修复才会回到稳定版和发行版内核", 14, INK, "middle")
f.footer("你能控制的是左边两列：补丁小、说明清楚、回应每一条意见")
f.save(__file__, "ch02_flow")
