import _common  # noqa: F401
from draw import *

f = Fig(1200, 560, "NAPI：第一个包按门铃，后面的自己去取", "从左到右是时间；一次中断之后关掉门铃，成批轮询，取空了再打开")

f.text(32, 130, "到达的包", 14, ORANGE, bold=True)
xs = [190, 270, 296, 322, 348, 374, 400, 430, 470, 505, 545, 600, 660, 1020]
for x in xs:
    f.rect(x, 112, 14, 26, ORANGE, rx=2)

f.text(32, 196, "硬中断", 14, RED, bold=True)
for x in (196, 1026):
    f.arrow(x, 142, x, 176, RED)
    f.rect(x - 4, 178, 56, 30, PALE[RED], RED)
    f.text(x + 24, 198, "IRQ", 13, INK, "middle", mono=True)
f.text(264, 168, "只做两件事：关掉这条队列的中断，napi_schedule()", 13, INK)

f.text(32, 262, "软中断轮询", 14, PURPLE, bold=True)
for x, w, n in ((270, 220, "取 64 个（用满预算）"), (500, 220, "又取 64 个"), (730, 150, "只取到 23 个")):
    f.rect(x, 240, w, 36, PALE[PURPLE], PURPLE)
    f.text(x + w / 2, 263, n, 14, INK, "middle", fit=w - 8)
f.rect(1090, 240, 70, 36, PALE[PURPLE], PURPLE)
f.text(1125, 263, "轮询", 14, INK, "middle")

f.text(32, 330, "中断开关", 14, GRAY, bold=True)
f.rect(150, 310, 60, 30, PALE[GREEN], GREEN)
f.text(180, 330, "开", 14, INK, "middle")
f.rect(210, 310, 690, 30, PALE[GRAY], GRAY)
f.text(555, 330, "关：这段时间到的包只进环，不打扰 CPU", 14, INK, "middle")
f.rect(900, 310, 126, 30, PALE[GREEN], GREEN)
f.text(963, 330, "开", 14, INK, "middle")
f.rect(1026, 310, 134, 30, PALE[GRAY], GRAY)
f.text(1093, 330, "关", 14, INK, "middle")

f.arrow(860, 278, 890, 306, GREEN)
f.text(870, 368, "不满预算 → napi_complete_done()，再开中断", 14, GREEN, "middle")
f.text(870, 390, "开完还要再看一眼环：关着时到的包不会补发中断", 13, RED, "middle")
f.text(300, 390, "用满预算 → 不开中断，还排在轮询名单上", 14, PURPLE, "middle")

f.footer("包少时靠中断（延迟低），包多时靠轮询（中断少）；预算让别人也能用 CPU")
f.save(__file__, "ch28_napi")
