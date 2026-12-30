"""Static checks of one unit against STYLE.md.

Usage: python3 tools/check_chapter.py ch11 | ch11/1 | mynvme 3
Problems go to stderr (exit code 1). The chapters the text refers to go to stdout, for a person to compare.
"""
import collections
import glob
import os
import re
import sys

import follow_lab

ROOT = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))
problems = []
refs = collections.Counter()


def read(path):
    with open(path, encoding="utf-8") as f:
        return f.read()


def bad(path, message, line=None):
    problems.append(f"{os.path.relpath(path, ROOT)}{f':{line}' if line else ''}: {message}")


def outline():
    text = read(os.path.join(ROOT, "STYLE.md")).split("## 全书目录", 1)[1].split("\n## ")[0]
    return {n: t.strip() for n, t in re.findall(r"(?:^|｜)(\d\d) ([^｜\n]+)", text, re.M)}


def no_code(text):
    """The text with fenced code blocks emptied; line numbers stay."""
    return re.sub(r"^[ \t]*(```|~~~).*?^[ \t]*\1[ \t]*$", lambda m: "\n" * m[0].count("\n"), text, flags=re.M | re.S)


def sections(text):
    """[(heading, body)] of the ## headings outside code blocks."""
    marks = [(m.start(), m.end(), m[1].strip()) for m in re.finditer(r"^## (.*)$", no_code(text), re.M)]
    lines = text.split("\n")
    plain = no_code(text)
    found = []
    for i, (start, _, title) in enumerate(marks):
        first = plain.count("\n", 0, start)
        end = plain.count("\n", 0, marks[i + 1][0]) if i + 1 < len(marks) else len(lines)
        found.append((title, "\n".join(lines[first + 1:end])))
    return found


def check_links(path, text):
    plain = re.sub(r"`[^`\n]*`", "", no_code(text))
    for m in re.finditer(r"\[((?:[^\[\]]|\[[^\]]*\])*)\]\(([^()\s]+)\)", plain):
        label, url = m.groups()
        if "://" in url or url.startswith("#"):
            continue
        line = plain.count("\n", 0, m.start()) + 1
        target = os.path.normpath(os.path.join(os.path.dirname(path), url.split("#")[0]))
        if not os.path.exists(target) or not target.startswith(ROOT + os.sep):
            bad(path, f"broken link {url}", line)
        number = re.match(r"第 (\d\d) 章", label)
        if number and f"/ch{number[1]}_" not in target:
            bad(path, f"'{label}' links to another chapter: {url}", line)
    titles = outline()
    for m in re.finditer(r"第 ?(\d+) ?章", no_code(text)):
        refs[m[1]] += 1
        if m[1] not in titles:
            bad(path, f"'{m[0]}' is not a chapter of the outline", no_code(text).count("\n", 0, m.start()) + 1)
    if re.search(r"^\s*```\s*mermaid", text, re.M):
        bad(path, "mermaid is not allowed")


CJK = re.compile("[\u4e00-\u9fff]")


def traditional(c):
    """GB2312 holds the simplified characters; a Chinese character outside it is traditional (or too rare to use)."""
    try:
        c.encode("gb2312")
        return False
    except UnicodeEncodeError:
        return True


def english_prose(text):
    """(line, what) of the headings and paragraphs of a Chinese page that are English."""
    plain = no_code(text)
    plain = re.sub(r"<!--.*?-->|`[^`\n]*`|\]\([^()\s]*\)|</?[a-zA-Z][^>\n]*>",
                   lambda m: "\n" * m[0].count("\n"), plain, flags=re.S)
    units = []   # [first line, text]: a heading, list item or table row alone, other lines by paragraph
    joined = False
    for n, line in enumerate(plain.split("\n"), 1):
        line = re.sub(r"^\s*(>\s*)+", "", line).strip()
        alone = re.match(r"#{1,6} |\||([-*+]|\d+\.) ", line)
        if line and joined and not alone:
            units[-1][1] += " " + line
        elif line:
            units.append([n, line])
        joined = bool(line) and not line.startswith(("#", "|"))
    for n, unit in units:
        if CJK.search(unit):
            continue
        # A sentence is four English words in a row. A heading such as "Build and run" is shorter, but starts
        # with a capitalised word; "### 11.3 debugfs" or a list of terms is not prose.
        heading = re.match(r"#{1,6} +([\d.]+ +)?", unit)
        title = heading and re.match(r"[A-Z][a-z]+\b", unit[heading.end():]) and unit[heading.end():] != "Labs"
        if title or re.search(r"(?:\b[A-Za-z][A-Za-z'’-]*[ ,;:.]+){3}[A-Za-z]{2,}", unit):
            yield n, unit


def check_language(folder, english=()):
    """Simplified characters in every text file; no English pages or figure titles (except the files in `english`)."""
    for base, dirs, names in os.walk(folder):
        dirs[:] = [d for d in dirs if d != "my" and not d.startswith("my.bak-")]
        for name in sorted(names):
            path = os.path.join(base, name)
            try:
                text = read(path)
            except UnicodeDecodeError:
                continue
            found = sorted({c for c in CJK.findall(text) if traditional(c)})
            if found:
                line = next(n for n, t in enumerate(text.split("\n"), 1) if any(c in t for c in found))
                bad(path, f"traditional (or very rare) characters: {''.join(found[:20])}", line)
            if not name.endswith(".md") or path in english:
                continue
            for line, unit in english_prose(text):
                bad(path, f"English in a Chinese page: {unit[:60]!r}", line)
            for image in re.findall(r"!\[[^\]]*\]\(([^)\s]+\.svg)\)", no_code(text)):
                svg = os.path.join(base, image)
                title = re.search(r"<text [^>]*>([^<]*)</text>", read(svg)) if os.path.exists(svg) else None
                if title and not CJK.search(title[1]):
                    bad(path, f"{image}: the title of the figure is not Chinese: {title[1][:60]!r}")


def quote_keys(path, text, keys):
    for key in keys:
        if not re.search(rf"^> \*\*{key}\*\*：\S", text, re.M):
            bad(path, f"the quote block has no '> **{key}**：'")


def figures(path, text, least, most):
    images = re.findall(r"!\[[^\]]*\]\(([^)\s]+)\)", no_code(text))
    if not least <= len(images) <= most:
        bad(path, f"{len(images)} figures, expected {least} to {most}")
    return images


def check_chapter(folder):
    path = os.path.join(folder, "README.md")
    if not os.path.exists(path):
        return bad(path, "missing")
    text = read(path)
    number = os.path.basename(folder)[2:4]
    if not text.startswith(f"# 第 {number} 章　"):
        bad(path, f"the first line must be '# 第 {number} 章　title'", 1)
    labs = sorted(d for d in glob.glob(os.path.join(folder, "labs", "lab*")) if os.path.exists(os.path.join(d, "README.md")))
    mapping = number == "00"   # the map chapter has no labs
    quote_keys(path, text, ["这一章你会得到", "内核源码"] + ([] if mapping else ["Labs"]))
    for m in re.finditer(r"^> \*\*(这一章你会得到|内核源码)\*\*.*$", text, re.M):
        if not m[0].endswith("  "):
            bad(path, "this quote line must end with two spaces", text.count("\n", 0, m.start()) + 1)

    found = sections(text)
    titles = [t for t, _ in found]
    numbered = [re.match(r"(\d+)\. (.*)", t) for t in titles[:-1]]
    if not titles or titles[-1] != "本章小结" or not all(numbered):
        return bad(path, f"expected numbered '## N. …' sections and then '## 本章小结', got {titles}")
    if [int(m[1]) for m in numbered] != list(range(1, len(numbered) + 1)):
        bad(path, f"the section numbers are not 1, 2, 3, …: {[m[1] for m in numbered]}")
    names = [m[2] for m in numbered]
    tail = ["版本差异", "跑起来", "常见错误", "Labs", "面试常见问题", "练习"]
    if mapping and "Labs" not in names:
        tail.remove("Labs")
    if names[-len(tail):] != tail:
        bad(path, f"the last sections must be {'、'.join(tail)}、本章小结")
    if len(names) < len(tail) + 3 or not names[0].startswith("为什么需要") or not names[1].startswith("类比"):
        bad(path, "the chapter starts with '1. 为什么需要…', '2. 类比：…' and at least one section on a concept")
    body = {re.sub(r"^\d+\. ", "", t): b for t, b in found}
    analogy = found[1][1] if len(found) > 1 else ""
    if "![" not in analogy or not re.search(r"^\|.*\|\s*\n\|[ :|-]+\|", analogy, re.M):
        bad(path, "the 类比 section needs the main figure and a table that maps the analogy to its parts")
    if "```" not in body.get("跑起来", ""):
        bad(path, "跑起来 shows no commands and output")
    header = re.search(r"^\|(.*)\|\s*\n\|[ :|-]+\|", body.get("常见错误", ""), re.M)
    if not header or len(re.split(r"(?<!\\)\|", header[1])) != 3:
        bad(path, "常见错误 needs a table with three columns")
    got = body.get("面试常见问题", "").count("<summary>")
    if got < 5:
        bad(path, f"面试常见问题: {got} <details> blocks, at least 5")
    exercises = body.get("练习", "")
    got = len(re.findall(r"^\d+\. ", re.sub(r"<details.*?</details>", "", exercises, flags=re.S), re.M))
    if got < 2 or "<summary>" not in exercises:
        bad(path, f"练习: {got} numbered exercises, at least 2, with the answers in <details>")
    points = len(re.findall(r"^- ", body.get("本章小结", ""), re.M))
    if not 5 <= points <= 8:
        bad(path, f"本章小结 has {points} points, expected 5 to 8")
    if not mapping:
        if body.get("Labs", "").count("<!-- labs -->") != 1:
            bad(path, "the Labs section needs one line <!-- labs -->")
        for lab in labs:
            link = f"(labs/{os.path.basename(lab)}/README.md)"
            if link not in body.get("Labs", ""):
                bad(path, f"the Labs section does not link to {link[1:-1]}")
        if not labs:
            bad(path, "the chapter has no lab")
    last = text.rstrip().rsplit("\n", 1)[-1]
    if not re.match(r"上一章：|下一章：", last):
        bad(path, "the last paragraph must be '上一章：…　｜　下一章：…'")
    length = len(re.sub(r"^```.*?^```", "", text, flags=re.M | re.S))
    if not 8000 <= length <= 18000:
        bad(path, f"{length} characters without the code blocks, expected 8000 to 18000")
    for image in figures(path, text, 4, 8):
        stem = re.sub(rf"^ch{number}_", "", os.path.splitext(os.path.basename(image))[0])
        if not os.path.exists(os.path.join(folder, "images", "src", stem + ".py")):
            bad(path, f"{image} has no source images/src/{stem}.py")
    check_links(path, text)


def check_lab(folder):
    path = os.path.join(folder, "README.md")
    if not os.path.exists(path):
        return bad(path, "missing")
    text = read(path)
    chapter = os.path.basename(os.path.dirname(os.path.dirname(folder)))[2:4]
    lab = re.match(r"lab(\d+)_", os.path.basename(folder))[1]
    if not text.startswith(f"# Lab {chapter}/{lab}　"):
        bad(path, f"the first line must be '# Lab {chapter}/{lab}　title'", 1)
    quote_keys(path, text, ["你会做出", "难度", "需要先会"])
    found = sections(text)
    titles = [t for t, _ in found]
    steps = [m[1] for m in (re.match(r"第 (\d+) 步", t) for t in titles) if m]
    # a page with 完整答案 is in the new format; the old one is accepted until every lab is rewritten
    new = "完整答案" in titles
    expected = (["目标", "准备"] + [f"第 {i} 步" for i in range(1, len(steps) + 1)] + ["完整答案"] * new
                + ["做完了？", "想更进一步"])
    if [t.split("　")[0] for t in titles] != expected or not steps:
        bad(path, f"the sections must be {', '.join(expected)}; got {', '.join(titles)}")
    for title, body in found:
        if title == "目标" and "```" not in body:
            bad(path, "目标 shows no output")
        if re.match(r"第 \d+ 步", title) and new:
            parts = [t.strip() for t in re.findall(r"^### (.*)$", no_code(body), re.M)]
            wanted = ["要解决什么", "概念", "怎么想", "写代码", "跑一跑"]
            if [t for t in parts if t in wanted] != wanted:
                bad(path, f"{title}: needs the ### headings {'、'.join(wanted)}, in this order")
        elif re.match(r"第 \d+ 步", title):
            missing = [k for k in ("做什么", "为什么", "动手", "你应该看到") if f"**{k}**" not in body]
            if missing:
                bad(path, f"{title}: no {'、'.join(missing)}")
    if not re.match(rf"回到：\[第 {chapter} 章\]\(\.\./\.\./README\.md\)", text.rstrip().rsplit("\n", 1)[-1]):
        bad(path, f"the last line must be '回到：[第 {chapter} 章](../../README.md)'")
    for part in ("starter", "solution"):
        if not os.path.isdir(os.path.join(folder, part)):
            bad(path, f"no {part}/ folder")
    tests = [t for t in ("test.sh", "host-test.sh") if os.path.exists(os.path.join(folder, t))]
    if len(tests) != 1:
        bad(path, f"one of test.sh or host-test.sh, found {tests}")
    for source in glob.glob(os.path.join(folder, "starter", "**", "*"), recursive=True):
        if os.path.isfile(source):
            with open(source, encoding="utf-8", errors="replace") as f:
                for n, line in enumerate(f, 1):
                    for todo in re.findall(r"TODO\((\d+)\)", line):
                        if todo not in steps:
                            bad(source, f"TODO({todo}) but the README has no step {todo}", n)
    config = os.path.join(folder, "config")
    if os.path.exists(config):
        kernel = read(config).strip()
        if not os.path.exists(os.path.join(ROOT, "env", "configs", f"{kernel}.config")):
            bad(config, f"no env/configs/{kernel}.config")
        if f"env/build-kernel.sh {kernel}" not in text:
            bad(path, f"the lab needs the {kernel} kernel: say env/build-kernel.sh {kernel}")
    if new:
        problems.extend(follow_lab.check(folder))
        for image in figures(path, text, 1, 2):
            stem = re.sub(rf"^ch{chapter}_", "", os.path.splitext(os.path.basename(image))[0])
            if not os.path.exists(os.path.join(folder, "images", "src", stem + ".py")):
                bad(path, f"{image} has no source images/src/{stem}.py")
    check_links(path, text)


def check_project(name, last):
    folder = os.path.join(ROOT, "projects", name)
    path = os.path.join(folder, "README.md")
    if not os.path.exists(path):
        return bad(path, "missing")
    text = read(path)
    if not text.startswith("# "):
        bad(path, "the first line must be '# title'", 1)
    figures(path, text, 1, 99)
    check_links(path, text)
    # the Chinese twin of the English README is the home of the project on the website
    home = os.path.join(folder, "README.zh.md")
    zh = read(home) if os.path.exists(home) else ""
    if not zh:
        bad(home, "missing")
    else:
        if not zh.startswith(f"# {name}："):
            bad(home, f"the first line must be '# {name}：title'", 1)
        figures(home, zh, 1, 99)
        check_links(home, zh)
        if "(README.zh.md)" not in text:
            bad(path, "no link to README.zh.md")
    check_language(folder, english=[path])
    for n in range(0, last + 1):
        if not os.path.isdir(os.path.join(folder, "src", f"step{n:02d}")):
            bad(path, f"no src/step{n:02d}")
    if not any(os.path.exists(os.path.join(folder, "tests", t)) for t in ("test.sh", "host-test.sh")):
        bad(path, "no tests/test.sh")
    for n in range(1, last + 1):
        doc = os.path.join(folder, "docs", f"step{n:02d}", "README.md")
        for page, content in ((path, text), (home, zh)):
            if f"(docs/step{n:02d}/README.md)" not in content:
                bad(page, f"no link to docs/step{n:02d}/README.md")
        if not os.path.exists(doc):
            bad(doc, "missing")
            continue
        step = read(doc)
        if not step.startswith(f"# {name} 第 {n} 步　"):
            bad(doc, f"the first line must be '# {name} 第 {n} 步　title'", 1)
        quote_keys(doc, step, ["你会做出"])
        titles = [t for t, _ in sections(step)]
        wanted = ["背景", "动手", "测试", "你应该看到"]
        if [t for t in titles if t in wanted] != wanted:
            bad(doc, f"needs the sections {'、'.join(wanted)} in this order, got {titles}")
        if f"env/project test {name} {n}" not in step:
            bad(doc, f"does not say how to test: env/project test {name} {n}")
        figures(doc, step, 1, 99)
        check_links(doc, step)


def main(args):
    if len(args) == 2:
        check_project(args[0], int(args[1]))
    else:
        chapter, _, lab = args[0].partition("/")
        folders = glob.glob(os.path.join(ROOT, "steps", chapter + "_*"))
        if not folders:
            sys.exit(f"no chapter {chapter}")
        labs = sorted(glob.glob(os.path.join(folders[0], "labs", f"lab{lab or '*'}_*")))
        if lab and not labs:
            sys.exit(f"no lab {args[0]}")
        for folder in [folders[0]] if not lab else labs:
            check_language(folder)
        if not lab:
            check_chapter(folders[0])
        for folder in labs:
            check_lab(folder)
    titles = outline()
    for number in sorted(refs):
        print(f"第 {number} 章 ×{refs[number]}　{titles.get(number, '?')}")
    if problems:
        sys.exit("\n".join(problems))


if len(sys.argv) not in (2, 3):
    sys.exit(__doc__)
main(sys.argv[1:])
