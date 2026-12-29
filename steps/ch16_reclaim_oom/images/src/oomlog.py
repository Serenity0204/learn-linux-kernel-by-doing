import _common  # noqa: F401
from draw import *

f = Fig(1200, 690, "一份 OOM 报告的五段", "Lab 16/2 里那份真实日志的节选；从上到下读")


def part(y, h, color, lines, title, notes):
    f.rect(32, y, 790, h, PALE[color], color, rx=8)
    for i, s in enumerate(lines):
        f.text(46, y + 22 + 19 * i, s, 12, mono=True, fit=770)
    f.rect(850, y, 318, h, WHITE, color, rx=8)
    f.text(866, y + 23, title, 15, color, bold=True)
    for i, s in enumerate(notes):
        f.text(866, y + 45 + 19 * i, s, 13, fit=295)
    f.arrow(848, y + h / 2, 826, y + h / 2, color)


part(94, 72, BLUE, ["report invoked oom-killer: gfp_mask=0x140dca(GFP_HIGHUSER_MOVABLE|…),",
                    "  order=0, oom_score_adj=0", "Call trace:  … do_anonymous_page …"],
     "① 谁的分配触发的", ["只说明它倒霉撞上了"])
part(178, 92, PURPLE, ["Mem-Info:", "Node 0 DMA free:4424kB boost:4096kB min:6044kB low:6528kB ...",
                       "Free swap  = 0kB", "Total swap = 0kB"],
     "② 当时内存的样子", ["free 低于 min；没有 swap，", "匿名页一页也收不走"])
part(282, 112, GRAY, ["[  pid  ] ...  rss ... pgtables_bytes swapents oom_score_adj name",
                      "[     69] ...  25677 ...    241664          0          -600 database",
                      "[     70] ...   7757 ...     98304          0           500 worker",
                      "[     71] ...  22681 ...    221184          0             0 report"],
     "③ 候选名单（单位：页）", ["rss 最大的是 database，", "但被调低了分数"])
part(406, 54, GOLD, ["oom-kill:constraint=CONSTRAINT_NONE,...,global_oom,task=worker,pid=70"],
     "④ 一行总结", ["全局还是 cgroup；选了谁"])
part(472, 92, RED, ["Out of memory: Killed process 70 (worker) total-vm:31572kB,",
                    "  anon-rss:30768kB, file-rss:260kB, shmem-rss:0kB, UID:0",
                    "  pgtables:96kB oom_score_adj:500"],
     "⑤ 结果", ["被杀的不是触发者，", "也不是占用最大的"])
f.footer("先看是全局还是 cgroup，再看内存去了哪里，最后才看杀了谁")
f.save(__file__, "ch16_oomlog")
