"""Builds the tutorial website from the README.md files and sources in steps/.

Usage: pip install -r tools/site/requirements.txt && python tools/site/build.py [output folder]
"""
import html
import os
import re
import shutil
import sys

import markdown
from markdown.preprocessors import Preprocessor
from pygments import highlight
from pygments.formatters import HtmlFormatter
from pygments.lexers import get_lexer_by_name

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.normpath(os.path.join(HERE, "..", ".."))
STEPS = os.path.join(ROOT, "steps")
OUT = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, "_site")
REPO = "https://github.com/Serenity0204/learn-linux-kernel-by-doing"
BLOB = REPO + "/blob/master/"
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
    """All source files below a folder of the repository, as relative paths; headers first, user programs last."""
    top, found = os.path.join(ROOT, folder), []
    for base, _, names in os.walk(top):
        found += [os.path.relpath(os.path.join(base, n), top) for n in names if language(n)]
    return sorted(found, key=lambda n: ("/" in n, not n.endswith(".h"), n in ("Kbuild", "Makefile"), n))


class KeepTabs(Preprocessor):
    """Python-Markdown turns every tab into spaces. Keep the tabs of fenced code blocks: readers copy
    that code into kernel sources and Makefiles. Takes the place of its "normalize_whitespace"."""

    def run(self, lines):
        fence, out = None, []
        for line in "\n".join(lines).replace("\x02", "").replace("\x03", "").replace("\r", "").split("\n"):
            mark = re.match(r"(`{3,}|~{3,})", line)
            if fence is None and mark:
                fence = mark[1]
            elif fence and line.rstrip() == fence:
                fence = None
            elif fence:
                out.append(line)
                continue
            line = line.expandtabs(self.md.tab_length)
            out.append(line if line.strip(" ") else "")
        return out + ["", ""]


# Buttons only on blocks that are highlighted as code (not on program output, not on diffs: the +/- would come along).
COPY = """<script>
for (const block of document.querySelectorAll("article .codehilite")) {
  if (!navigator.clipboard || !block.querySelector("pre span[class]:not(.w)") || block.querySelector(".gi, .gd")) continue;
  const button = document.createElement("button");
  button.className = "copy"; button.type = "button"; button.textContent = "复制";
  button.onclick = () => navigator.clipboard.writeText(block.querySelector("pre").textContent)
    .then(() => { button.textContent = "已复制"; setTimeout(() => button.textContent = "复制", 1500); });
  block.append(button);
  block.classList.add("copyable");
}
</script>"""


PAGES = {}   # folder in the repository -> folder of the page on the site


def front(path):
    """The file a page is made of. A project's README.md is English, for GitHub; the site shows its Chinese twin."""
    return "README.zh.md" if path.startswith("projects/") and path.count("/") == 1 else "README.md"


class Page:
    """One README.md (README.zh.md for the front page of a project).

    `path` is its folder on the site: ch07_chardev/labs/lab1_fifo (in the repository below steps/),
    or projects/mynvme and projects/mynvme/docs/step01 (the same in the repository).
    """

    def __init__(self, path):
        self.path = path
        project = path.startswith("projects/")
        self.repo = path if project else "steps/" + path
        self.base = self.repo                     # where the sources shown on the page are
        self.depth = path.count("/") + 1
        self.up = "../" * self.depth
        self.text = read(ROOT, self.repo, front(path))
        self.chapter = "/".join(path.split("/")[:2]) if project else path.split("/")[0]
        self.labs = []                            # of a chapter; a project keeps its steps here
        self.step = None
        first = self.text.split("\n", 1)[0]
        got = re.search(r"\*\*(?:这一章你会得到|你会做出)\*\*：(.*)", self.text)
        if project and path.count("/") == 1:      # the front page of a project, free in form
            self.number = path.split("/")[1]
            self.title = re.sub(rf"^# (?:{re.escape(self.number)}\b\s*[:：—-]*\s*)?", "", first) or self.number
            got = got or re.search(r"^> (.+)$", self.text, re.M) or re.search(r"\n\n([^#!>\n<|`][^\n]*)", self.text)
        elif project:
            m = re.match(r"# (\S+) 第 (\d+) 步\s*(.*)", first)
            if not m:
                sys.exit(f"{self.repo}/README.md: the first line must be '# mynvme 第 1 步　…'")
            self.step, self.title = int(m[2]), m[3]
            self.number = f"{m[1]} 第 {m[2]} 步"
            self.base = "/".join(path.split("/")[:2])
        else:
            m = re.match(r"# 第 (\d\d) 章\s*(.*)", first) or re.match(r"# Lab (\d\d/\d)\s*(.*)", first)
            if not m:
                sys.exit(f"{path}/README.md: the first line must be '# 第 07 章　…' or '# Lab 07/1　…'")
            self.number, self.title = m.groups()
        self.summary = re.sub(r"[*`]", "", got.group(1).strip()) if got else sys.exit(f"{self.repo}: no summary line")
        PAGES[self.repo] = path
        # Source files that are printed on this page, so that links to them stay on it.
        if self.step:
            start = self.files(f"src/step{self.step - 1:02d}")
            given = f"src/start{self.step:02d}"       # what env/project adds on top, if anything
            if os.path.isdir(os.path.join(ROOT, self.base, given)):
                extra = self.files(given)
                gone = os.path.join(ROOT, self.base, given, "REMOVE")
                drop = {os.path.basename(n) for n in extra}
                drop.update(read(gone).split() if os.path.exists(gone) else [])
                start = [n for n in start if os.path.basename(n) not in drop] + extra
            self.start = start + self.files("tests")
            self.answer = self.files(f"src/step{self.step:02d}")
            names = self.start + self.answer
        else:
            names = [] if project else sources(self.repo)
            if project:                           # the front page shows the last finished step
                done = [d for d in sorted(os.listdir(os.path.join(ROOT, self.repo, "docs"))) if d.startswith("step")]
                names = self.files(f"src/{done[-1]}") + self.files("tests") if done else []
        self.shown = names
        self.embedded = {f"{self.base}/{n}": n for n in names}

    def files(self, folder):
        return [f"{folder}/{n}" for n in sources(f"{self.base}/{folder}")]

    def link(self, url):
        """Links work on GitHub as written; here they point to pages and embedded sources."""
        if "://" in url or url.startswith("#") or url.startswith("images/"):
            return url
        target = os.path.normpath(os.path.join(self.repo, url))
        if not os.path.exists(os.path.join(ROOT, target)):
            sys.exit(f"{self.repo}: broken link {url}")
        folder = os.path.dirname(target)
        if folder in PAGES and os.path.basename(target) == front(PAGES[folder]):
            return self.up + PAGES[folder] + "/"
        inside = [k for k in self.embedded if k.startswith(target + "/")]
        if os.path.isdir(os.path.join(ROOT, target)) and inside:
            return "#code-" + self.embedded[inside[0]]
        if target in self.embedded:
            return "#code-" + self.embedded[target]
        return BLOB + target

    def body(self):
        text = self.text.replace("<details>", '<details markdown="1">')
        md = markdown.Markdown(extensions=["tables", "fenced_code", "codehilite", "md_in_html", "sane_lists", "toc"],
                               extension_configs={"codehilite": {"guess_lang": False},
                                                  "toc": {"slugify": lambda value, sep: re.sub(r"\s+", sep, value.strip())}})
        md.preprocessors.register(KeepTabs(md), "normalize_whitespace", 30)
        out = md.convert(text)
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
        src = read(ROOT, page.base, n)
        pretty = highlight(src, get_lexer_by_name(language(os.path.basename(n))), HtmlFormatter(cssclass="codehilite"))
        panels.append(f'<section class="file" id="code-{n}"><header><strong>{n}</strong><span>{src.count(chr(10))} 行</span>'
                      f'<a class="open" href="{BLOB}{page.base}/{n}">在 GitHub 上打开</a></header>{pretty}</section>')
    tabs = "".join(f'<a href="#code-{n}">{n}</a>' for n in names)
    return f'<h2>{title}</h2>{intro}<nav class="tabs" aria-label="文件">{tabs}</nav>{"".join(panels)}'


def solution(page, names):
    return f'<details class="solution"><summary>参考答案（先自己做完再看）</summary>{code(page, names, "参考答案")}</details>'


def lab_cards(page, prefix):
    rows = "".join(f'<li><a href="{prefix}{lab.path}/"><strong>Lab {lab.number}　{html.escape(lab.title)}</strong>'
                   f'<span>{html.escape(lab.summary)}</span></a></li>' for lab in page.labs)
    return f'<ul class="labs">{rows}</ul>'


def sidebar(chapters, projects, current, up):
    out = [f'<a class="brand" href="{up or "./"}">{NAME}</a><p class="tagline">{TAGLINE}</p>']

    def entry(p, number, text=None):
        here = ' aria-current="page"' if p is current else ""
        out.append(f'<li><a href="{up}{p.path}/"{here}><b>{number}</b>{html.escape(text or p.title)}</a></li>')

    for part, first, last in PARTS:
        inside = [c for c in chapters if first <= int(c.number) <= last]
        if not inside:
            continue
        out.append(f"<h2>{part}</h2><ol>")
        for c in inside:
            entry(c, c.number)
            for lab in c.labs if current and current.chapter == c.chapter else []:
                entry(lab, "lab" + lab.number.split("/")[1])
        out.append("</ol>")
    if projects:
        out.append("<h2>项目</h2><ol>")
        for i, project in enumerate(projects, 1):
            entry(project, f"P{i}", project.number)
            for s in project.labs if current and current.chapter == project.chapter else []:
                entry(s, f"步{s.step}")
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
{COPY}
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


def load_projects():
    top = os.path.join(ROOT, "projects")
    found = []
    for name in sorted(os.listdir(top)) if os.path.isdir(top) else []:
        if os.path.exists(os.path.join(top, name, "README.zh.md")):
            project = Page(f"projects/{name}")
            docs = os.path.join(top, name, "docs")
            project.labs = [Page(f"projects/{name}/docs/{d}") for d in sorted(os.listdir(docs) if os.path.isdir(docs) else [])
                            if os.path.exists(os.path.join(docs, d, "README.md"))]
            found.append(project)
    return found


def main():
    chapters = [Page(d) for d in sorted(os.listdir(STEPS)) if d.startswith("ch") and os.path.exists(os.path.join(STEPS, d, "README.md"))]
    pages = []
    for c in chapters:
        labs = os.path.join(STEPS, c.path, "labs")
        if os.path.isdir(labs):
            c.labs = [Page(f"{c.path}/labs/{d}") for d in sorted(os.listdir(labs)) if os.path.exists(os.path.join(labs, d, "README.md"))]
        pages += [c] + c.labs
    projects = load_projects()
    for project in projects:
        pages += [project] + project.labs
    shutil.rmtree(OUT, ignore_errors=True)
    for p in pages:
        body, extra = p.body(), ""
        if p in chapters:
            demo = [f for f in sources(p.repo) if f.startswith("demo/")]
            if demo:
                extra = f'<section class="sources">{code(p, demo, "本章 demo 的代码")}</section>'
            body = body.replace("<!-- labs -->", lab_cards(p, p.up))
        elif p.step:
            home = next(x for x in projects if p in x.labs)
            body = f'<p class="crumb">项目 <a href="{p.up}{home.path}/">{home.number}</a> 的第 {p.step} 步</p>' + body
            extra = f'<section class="sources">{code(p, p.start, "起始代码与测试")}</section>{solution(p, p.answer)}'
        elif p in projects:
            extra = f'<section class="sources">{code(p, p.shown, "源代码与测试（最新完成的一步）")}</section>'
        else:
            home = next(c for c in chapters if p in c.labs)
            files = sources(p.repo)
            body = f'<p class="crumb">第 {home.number} 章的 lab：<a href="{p.up}{home.path}/">{html.escape(home.title)}</a></p>' + body
            extra = (f'<section class="sources">{code(p, [f for f in files if f.startswith("starter/")] + [f for f in files if f in ("test.sh", "host-test.sh")], "起始代码与测试")}</section>'
                     + solution(p, [f for f in files if f.startswith("solution/")]))
        write(os.path.join(OUT, p.path, "index.html"),
              html_page(f"{p.number} {p.title} - {NAME}", sidebar(chapters, projects, p, p.up), f"<article>{body}</article>{pager(p, pages)}{extra}", p.up))
        images = os.path.join(ROOT, p.repo, "images")
        if os.path.isdir(images):
            shutil.copytree(images, os.path.join(OUT, p.path, "images"), ignore=lambda d, n: [x for x in n if not x.endswith(".svg") and x != d])

    def card(page, number, note):
        return (f'<li><a href="{page.path}/"><b>{number}</b><span><strong>{html.escape(page.title)}<small>{note}</small></strong>'
                f'{html.escape(page.summary)}</span></a></li>')

    cards = ""
    for part, first, last in PARTS:
        rows = "".join(card(c, c.number, f"{len(c.labs)} 个 lab") for c in chapters if first <= int(c.number) <= last)
        cards += f'<section><h2>{part}</h2><ol class="chapters">{rows}</ol></section>' if rows else ""
    if projects:
        rows = "".join(card(x, f"P{i}", f"{x.number} · {len(x.labs)} 步") for i, x in enumerate(projects, 1))
        cards += f'<section><h2>项目</h2><ol class="chapters">{rows}</ol></section>'
    start = f'<a class="button" href="{chapters[0].path}/">从第 {chapters[0].number} 章开始</a>' if chapters else ""
    home = f"""<div class="home"><h1>动手学 Linux 内核</h1>
<p class="lead">在 QEMU 里跑一个自己编译的 Linux 6.18，一步步写驱动、看内存、追调度。每章都有插图、真实输出和可以自动检查的 lab。</p>
<p class="actions">{start}<a href="{REPO}">GitHub 上的源代码</a></p>{cards}
<p><small>代码按 <a href="{BLOB}LICENSE">GPL-2.0</a> 发布，文字与插图按 <a href="{BLOB}LICENSE-docs">CC BY-SA 4.0</a> 发布。</small></p></div>"""
    write(os.path.join(OUT, "index.html"), html_page(f"动手学 {NAME}", sidebar(chapters, projects, None, ""), home, ""))
    write(os.path.join(OUT, "style.css"), read(HERE, "style.css") + HtmlFormatter(style="default").get_style_defs(".codehilite").replace("background: #f8f8f8;", ""))
    write(os.path.join(OUT, ".nojekyll"), "")
    print(f"wrote {len(pages) + 1} pages to {OUT}")


main()
