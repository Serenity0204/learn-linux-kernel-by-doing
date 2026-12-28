"""Builds the tutorial website from the README.md files and sources in steps/.

Usage: pip install markdown pygments && python tools/site/build.py [output folder]
"""
import html
import os
import re
import shutil
import sys

import markdown
from pygments import highlight
from pygments.formatters import HtmlFormatter
from pygments.lexers import get_lexer_by_name

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.normpath(os.path.join(HERE, "..", ".."))
STEPS = os.path.join(ROOT, "steps")
OUT = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, "_site")
REPO = "https://github.com/Serenity0204/linux-kernel-by-doing"
BLOB = REPO + "/blob/main/"
NAME, TAGLINE = "Linux 内核", "动手学内核：每章都有 lab"
LANG = {".gdb": "bash", ".config": "bash", ".c": "c", ".h": "c", ".S": "gas", ".py": "python", ".sh": "bash", ".dts": "c"}
PARTS = [("开始", 0, 2), ("认识处理器", 3, 5), ("模块与驱动", 6, 11), ("内存", 12, 17), ("进程", 18, 19),
         ("并发与中断", 20, 23), ("调试与性能", 24, 26), ("I/O 与云", 27, 29)]


def read(*path):
    with open(os.path.join(*path), encoding="utf-8") as f:
        return f.read()


def write(path, text):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "w", encoding="utf-8") as f:
        f.write(text)


def language(name):
    return "make" if name in ("Kbuild", "Makefile") else LANG.get(os.path.splitext(name)[1])


def sources(folder):
    """All source files below a folder, as relative paths; headers first, user programs last."""
    found = []
    for base, _, names in os.walk(os.path.join(STEPS, folder)):
        found += [os.path.relpath(os.path.join(base, n), os.path.join(STEPS, folder)) for n in names if language(n)]
    return sorted(found, key=lambda n: ("/" in n, not n.endswith(".h"), n in ("Kbuild", "Makefile"), n))


class Page:
    """One README.md. `path` is its folder below steps/, e.g. ch07_chardev/labs/lab1_fifo."""

    def __init__(self, path):
        self.path = path
        self.depth = path.count("/") + 1
        self.up = "../" * self.depth
        self.text = read(STEPS, path, "README.md")
        self.chapter = path.split("/")[0]
        first = self.text.split("\n", 1)[0]
        m = re.match(r"# 第 (\d\d) 章\s*(.*)", first) or re.match(r"# Lab (\d\d/\d)\s*(.*)", first)
        if not m:
            sys.exit(f"{path}/README.md: the first line must be '# 第 07 章　…' or '# Lab 07/1　…'")
        self.number, self.title = m.groups()
        got = re.search(r"\*\*(?:这一章你会得到|你会做出)\*\*：(.*)", self.text)
        self.summary = re.sub(r"[*`]", "", got.group(1).strip()) if got else sys.exit(f"{path}: no summary line")
        self.labs = []

    def link(self, url):
        """Links work on GitHub as written; here they point to pages and embedded sources."""
        if "://" in url or url.startswith("#") or url.startswith("images/"):
            return url
        target = os.path.normpath(os.path.join(self.path, url))
        full = os.path.join(STEPS, target)
        if not os.path.exists(full):
            sys.exit(f"{self.path}: broken link {url}")
        if target.endswith("README.md"):
            return self.up + os.path.dirname(target) + "/"
        if target.startswith(self.path + "/") and os.path.isfile(full) and language(os.path.basename(target)):
            return "#code-" + target[len(self.path) + 1:]
        return BLOB + "steps/" + target

    def body(self):
        text = self.text.replace("<details>", '<details markdown="1">')
        out = markdown.markdown(text, extensions=["tables", "fenced_code", "codehilite", "md_in_html", "sane_lists", "toc"],
                                extension_configs={"codehilite": {"guess_lang": False},
                                                   "toc": {"slugify": lambda value, sep: re.sub(r"\s+", sep, value.strip())}})
        out = re.sub(r'<a href="([^"]+)"', lambda m: f'<a href="{self.link(m.group(1))}"', out)
        out = re.sub(r'<p><img alt="([^"]*)" src="([^"]+)" ?/?></p>',
                     r'<a class="figure" href="\2"><img alt="\1" src="\2"></a>', out)
        # The last paragraph holds the previous / next links for GitHub. The site has its own.
        out = re.sub(r"(<hr ?/?>\s*)?<p>(上一章|下一章|回到)：?(?:(?!</p>).)*</p>\s*$", "", out, flags=re.S)
        return out.replace("<table>", '<div class="scroll"><table>').replace("</table>", "</table></div>")


def code(page, names, title, intro=""):
    if not names:
        return ""
    panels = []
    for n in names:
        src = read(STEPS, page.path, n)
        pretty = highlight(src, get_lexer_by_name(language(os.path.basename(n))), HtmlFormatter(cssclass="codehilite"))
        panels.append(f'<section class="file" id="code-{n}"><header><strong>{n}</strong><span>{src.count(chr(10))} 行</span>'
                      f'<a class="open" href="{BLOB}steps/{page.path}/{n}">在 GitHub 上打开</a></header>{pretty}</section>')
    tabs = "".join(f'<a href="#code-{n}">{n}</a>' for n in names)
    return f'<h2>{title}</h2>{intro}<nav class="tabs" aria-label="文件">{tabs}</nav>{"".join(panels)}'


def lab_cards(page, prefix):
    rows = "".join(f'<li><a href="{prefix}{lab.path}/"><strong>Lab {lab.number}　{html.escape(lab.title)}</strong>'
                   f'<span>{html.escape(lab.summary)}</span></a></li>' for lab in page.labs)
    return f'<ul class="labs">{rows}</ul>'


def sidebar(chapters, current, up):
    out = [f'<a class="brand" href="{up or "./"}">{NAME}</a><p class="tagline">{TAGLINE}</p>']
    for part, first, last in PARTS:
        inside = [c for c in chapters if first <= int(c.number) <= last]
        if not inside:
            continue
        out.append(f"<h2>{part}</h2><ol>")
        for c in inside:
            for p in [c] + (c.labs if current and current.chapter == c.chapter else []):
                here = ' aria-current="page"' if p is current else ""
                number = p.number if p is c else "lab" + p.number.split("/")[1]
                out.append(f'<li><a href="{up}{p.path}/"{here}><b>{number}</b>{html.escape(p.title)}</a></li>')
        out.append("</ol>")
    return "".join(out) + f'<a class="repo" href="{REPO}">GitHub 上的源代码</a>'


def html_page(title, side, main, up):
    return f"""<!DOCTYPE html>
<html lang="zh-CN">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<title>{html.escape(title)}</title>
<link rel="stylesheet" href="{up}style.css">
</head>
<body>
<a class="skip" href="#main">跳到正文</a>
<details class="menu"><summary>目录</summary><nav aria-label="章节">{side}</nav></details>
<aside><nav aria-label="章节">{side}</nav></aside>
<main id="main">{main}</main>
</body>
</html>
"""


def pager(page, pages):
    i, links = pages.index(page), []
    for j, label in ((i - 1, "上一页"), (i + 1, "下一页")):
        if 0 <= j < len(pages):
            p = pages[j]
            links.append(f'<a class="{"prev" if j < i else "next"}" href="{page.up}{p.path}/"><small>{label}</small>{p.number}　{html.escape(p.title)}</a>')
    return f'<nav class="pager" aria-label="前后页">{"".join(links)}</nav>'


def main():
    chapters = [Page(d) for d in sorted(os.listdir(STEPS)) if d.startswith("ch") and os.path.exists(os.path.join(STEPS, d, "README.md"))]
    pages = []
    for c in chapters:
        labs = os.path.join(STEPS, c.path, "labs")
        if os.path.isdir(labs):
            c.labs = [Page(f"{c.path}/labs/{d}") for d in sorted(os.listdir(labs)) if os.path.exists(os.path.join(labs, d, "README.md"))]
        pages += [c] + c.labs
    shutil.rmtree(OUT, ignore_errors=True)
    for p in pages:
        body, extra = p.body(), ""
        files = sources(p.path)
        if p in chapters:
            demo = [f for f in files if f.startswith("demo/")]
            if demo:
                extra = f'<section class="sources">{code(p, demo, "本章 demo 的代码")}</section>'
            body = body.replace("<!-- labs -->", lab_cards(p, p.up))
        else:
            home = next(c for c in chapters if p in c.labs)
            body = f'<p class="crumb">第 {home.number} 章的 lab：<a href="{p.up}{home.path}/">{html.escape(home.title)}</a></p>' + body
            extra = (f'<section class="sources">{code(p, [f for f in files if f.startswith("starter/")] + [f for f in files if f in ("test.sh", "host-test.sh")], "起始代码与测试")}</section>'
                     f'<details class="solution"><summary>参考答案（先自己做完再看）</summary>{code(p, [f for f in files if f.startswith("solution/")], "参考答案")}</details>')
        write(os.path.join(OUT, p.path, "index.html"),
              html_page(f"{p.number} {p.title} - {NAME}", sidebar(chapters, p, p.up), f"<article>{body}</article>{pager(p, pages)}{extra}", p.up))
        images = os.path.join(STEPS, p.path, "images")
        if os.path.isdir(images):
            shutil.copytree(images, os.path.join(OUT, p.path, "images"), ignore=lambda d, n: [x for x in n if not x.endswith(".svg") and x != d])
    cards = ""
    for part, first, last in PARTS:
        rows = "".join(f'<li><a href="{c.path}/"><b>{c.number}</b><span><strong>{html.escape(c.title)}<small>{len(c.labs)} 个 lab</small></strong>{html.escape(c.summary)}</span></a></li>'
                       for c in chapters if first <= int(c.number) <= last)
        cards += f'<section><h2>{part}</h2><ol class="chapters">{rows}</ol></section>' if rows else ""
    start = f'<a class="button" href="{chapters[0].path}/">从第 {chapters[0].number} 章开始</a>' if chapters else ""
    home = f"""<div class="home"><h1>动手学 Linux 内核</h1>
<p class="lead">在 QEMU 里跑一个自己编译的 Linux 6.18，一步步写驱动、看内存、追调度。每章都有插图、真实输出和可以自动检查的 lab。</p>
<p class="actions">{start}<a href="{REPO}">GitHub 上的源代码</a></p>{cards}</div>"""
    write(os.path.join(OUT, "index.html"), html_page(f"动手学 {NAME}", sidebar(chapters, None, ""), home, ""))
    write(os.path.join(OUT, "style.css"), read(HERE, "style.css") + HtmlFormatter(style="default").get_style_defs(".codehilite").replace("background: #f8f8f8;", ""))
    write(os.path.join(OUT, ".nojekyll"), "")
    print(f"wrote {len(pages) + 1} pages to {OUT}")


main()
