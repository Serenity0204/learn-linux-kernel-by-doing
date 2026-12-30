#!/usr/bin/env python3
"""Does what a reader of a lab page does: copies the code blocks of steps 1..N into a copy of starter/.

    tools/follow_lab.py ch07/1 [N] [-o DIR]   apply steps 1..N (default: all), print the folder
    tools/follow_lab.py ch07/1 --check        every step applies, and the last one gives solution/

A block to apply has a marker on the line before it (invisible on the page):

    <!-- code: FILE new -->              the block is the whole file (also for a new file)
    <!-- code: FILE append -->           add the block at the end (creates the file if need be)
    <!-- code: FILE todo N -->           the block replaces the comment with TODO(N); N#2: the 2nd such comment
    <!-- code: FILE func NAME -->        the block replaces the definition of NAME (function, table, asm routine)
    <!-- code: FILE before "TEXT" -->    insert above the one line that starts with TEXT (and above its comment)
    <!-- code: FILE diff -->             a diff block: ' ' context, '-' removed, '+' added; "@@" between hunks

    <!-- run -->                        a bash block to execute (labs whose steps are commands, such as git);
                                        it starts in the lab folder, a "cd" carries over to the next one
    <!-- code: none -->                 a c or diff block under "### 写代码" that is not to be typed in

Blocks without a marker are only for reading. A marked block belongs to the "## 第 N 步" it is in.
A page with <!-- run --> blocks cannot be compared with solution/: its proof is that the tests pass.
"""
import argparse
import os
import re
import shutil
import subprocess
import sys
import tempfile

ROOT = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))
MARKER = re.compile(r'^<!-- code: (\S+) (new|append|diff|todo (\d+)(?:#(\d+))?|func (\w+)|before "(.+)") -->$')


class Error(Exception):
    pass


def blocks(readme):
    """(step, line of the marker, file, operation, its argument, the lines of the block), and the step numbers."""
    with open(readme, encoding="utf-8") as f:
        lines = f.read().split("\n")
    found, steps, step, i = [], [], None, 0
    section, none = None, False                   # the ### heading we are under, "code: none" seen

    def fail(n, what):
        raise Error(f"{os.path.relpath(readme, ROOT)}:{n}: {what}")

    def closing(start):
        mark = re.match(r"\s*(`{3,}|~{3,})", lines[start])[1]
        for j in range(start + 1, len(lines)):
            if lines[j].strip() == mark:
                return j
        fail(start + 1, "this code block is not closed")

    while i < len(lines):
        line = lines[i]
        if re.match(r"\s*(```|~~~)", line):
            # most likely a forgotten marker: the reader would type it, the check would not
            if section == "写代码" and not none and re.match(r"\s*(```|~~~)\s*(c|diff|make|makefile|asm|dts)\b", line):
                fail(i + 1, "a code block under 写代码 without a marker (only for reading: <!-- code: none -->)")
            i, none = closing(i) + 1, False
            continue
        if line.startswith("### "):
            section = line[4:].strip()
        heading = re.match(r"## (.*)", line)
        if heading:
            section = None
            number = re.match(r"第 (\d+) 步", heading[1])
            step = int(number[1]) if number else None
            if step:
                steps.append(step)
        elif line.rstrip() == "<!-- code: none -->":
            none = True
        elif line.startswith("<!-- code:") or line.rstrip() == "<!-- run -->":
            run = line.rstrip() == "<!-- run -->"
            m = None if run else MARKER.match(line.rstrip())
            if not m and not run:
                fail(i + 1, f"unreadable marker: {line}")
            if step is None:
                fail(i + 1, "a marked block outside the steps")
            path, op, todo, nth, func, anchor = (None, "run", None, None, None, None) if run else m.groups()
            if path and (os.path.isabs(path) or ".." in path.split("/")):
                fail(i + 1, f"the file must be inside the lab: {path}")
            j = i + 1
            while j < len(lines) and not lines[j].strip():
                j += 1
            if j == len(lines) or not lines[j].startswith("```"):
                fail(i + 1, "no code block after the marker")
            if run and lines[j].strip() != "```bash":
                fail(i + 1, "a run block must be ```bash")
            end = closing(j)
            kind = op.split()[0]
            arg = (int(todo), int(nth or 0)) if kind == "todo" else func or anchor
            found.append((step, i + 1, path, kind, arg, lines[j + 1:end]))
            i = end
        i += 1
    if steps != list(range(1, len(steps) + 1)):
        fail(1, f"the steps must be numbered 1, 2, 3, …: {steps}")
    return found, len(steps)


def comment_above(text, i):
    """The first line of the comment that sits directly above line i, or i."""
    if i and text[i - 1].rstrip().endswith("*/"):
        for j in range(i - 1, -1, -1):
            if "/*" in text[j]:
                return j if text[j].lstrip().startswith("/*") else i
    j = i
    while j and re.match(r"\s*(//|# |#$)", text[j - 1]):
        j -= 1
    return j


def todo_comments(text, number):
    """[(first, end)] of the comments that mention TODO(number)."""
    found = []
    for i, line in enumerate(text):
        if f"TODO({number})" not in line or any(a <= i < b for a, b in found):
            continue
        prefix = re.match(r"\s*(//|#)", line)
        first, last = i, i
        if prefix:
            same = re.compile(r"\s*" + prefix[1])
            while first and same.match(text[first - 1]):
                first -= 1
            while last + 1 < len(text) and same.match(text[last + 1]):
                last += 1
        else:
            while first and "/*" not in text[first]:
                first -= 1
            while last + 1 < len(text) and "*/" not in text[last]:
                last += 1
        found.append((first, last + 1))
    return found


def definition(text, name):
    """(first, end) of the definition of a C or shell function, an initialised variable or an asm routine."""
    for i, line in enumerate(text):
        if line.startswith(f"{name}:"):
            for j in range(i + 1, len(text)):
                if re.match(rf"\s*\.size\s+{name}\s*,", text[j]):
                    return [(i, j + 1)]
    head = re.compile(rf"(?=[A-Za-z_])(?:[^=;(]*?\b)?{name}\s*(\(|(\[\w*\])?\s*=\s*\{{)")
    found = []
    for i, line in enumerate(text):
        if not head.match(line) or line.rstrip().endswith(";"):
            continue
        for j in range(i, len(text)):
            if text[j].rstrip() in ("}", "};"):
                found.append((i, j + 1))
                break
    return found


def only(found, what):
    if len(found) != 1:
        raise Error(f"{what}: found {len(found)} times, must be exactly once")
    return found[0]


def apply_diff(text, block):
    hunks = [[]]
    for line in block:
        if line.startswith("@@"):
            hunks.append([])
        else:
            hunks[-1].append(line or " ")
    for hunk in filter(None, hunks):
        if any(line[0] not in " +-" for line in hunk):
            raise Error("every line of a diff block starts with ' ', '+' or '-'")
        old = [line[1:] for line in hunk if line[0] != "+"]
        new = [line[1:] for line in hunk if line[0] != "-"]
        if not old:
            raise Error("a hunk needs at least one context or '-' line to find its place")
        places = [i for i in range(len(text) - len(old) + 1) if text[i:i + len(old)] == old]
        i = only(places, f"the lines of the hunk that starts with {old[0].strip()!r}")
        text[i:i + len(old)] = new
    return text


def apply(text, kind, arg, block):
    """text: the lines of a file, None if it does not exist. Returns the new lines."""
    if kind == "new":
        return list(block)
    if kind == "append":
        return block if text is None else text + [""] + block
    if text is None:
        raise Error("the file does not exist (use 'new')")
    if kind == "diff":
        return apply_diff(text, block)
    if kind == "todo":
        number, nth = arg
        found = todo_comments(text, number)
        if nth:
            if nth > len(found):
                raise Error(f"TODO({number}) #{nth}: there are only {len(found)}")
            first, end = found[nth - 1]
        else:
            first, end = only(found, f"a comment with TODO({number})")
        text[first:end] = block
        if not block and first and first < len(text) and not text[first - 1] and not text[first]:
            del text[first]
    elif kind == "func":
        first, end = only(definition(text, arg), f"the definition of {arg}")
        if block and re.match(r"\s*(/\*|//|# )", block[0]):
            first = comment_above(text, first)
        text[first:end] = block
    else:
        lines = [i for i, line in enumerate(text) if line.startswith(arg)]
        i = comment_above(text, only(lines, f"a line that starts with {arg!r}"))
        text[i:i] = block + [""]
    return text


def lab_folder(name):
    chapter, _, lab = name.partition("/")
    steps = os.path.join(ROOT, "steps")
    for c in sorted(os.listdir(steps)):
        labs = os.path.join(steps, c, "labs")
        if c.startswith(chapter + "_") and os.path.isdir(labs):
            for d in sorted(os.listdir(labs)):
                if d.startswith(f"lab{lab}_"):
                    return os.path.join(labs, d)
    raise Error(f"no lab {name}")


def follow(folder, out, last=None):
    """Writes starter/ plus the blocks of steps 1..last into out (which must not exist)."""
    readme = os.path.join(folder, "README.md")
    found, steps = blocks(readme)
    if not found:
        raise Error(f"{os.path.relpath(readme, ROOT)} has no code blocks to follow")
    if last is None:
        last = steps
    if not 0 <= last <= steps:
        raise Error(f"this lab has steps 1 to {steps}")
    shutil.copytree(os.path.join(folder, "starter"), out)
    cwd = os.path.abspath(out)
    for step, line, name, kind, arg, block in found:
        if step > last:
            continue
        if kind == "run":
            cwd = run_block(block, cwd, f"{os.path.relpath(readme, ROOT)}:{line}: step {step}")
            continue
        path = os.path.join(out, name)
        text = None
        if os.path.exists(path):
            with open(path, encoding="utf-8") as f:
                text = f.read().rstrip("\n").split("\n")
        try:
            text = apply(text, kind, arg, block)
        except Error as e:
            raise Error(f"{os.path.relpath(readme, ROOT)}:{line}: step {step}, {name}: {e}") from None
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(path, "w", encoding="utf-8") as f:
            f.write("\n".join(text) + "\n")


def run_block(block, cwd, where):
    """Executes one bash block in cwd and returns the folder it ends in."""
    with tempfile.NamedTemporaryFile("r") as end:
        script = "set -euo pipefail\n" + "\n".join(block) + '\npwd > "$FOLLOW_CWD"\n'
        done = subprocess.run(["bash", "-c", script], cwd=cwd, env={**os.environ, "FOLLOW_CWD": end.name},
                              stdin=subprocess.DEVNULL, capture_output=True, text=True, timeout=600)
        if done.returncode:
            raise Error(f"{where}: the commands fail ({done.returncode}):\n{done.stderr[-2000:]}")
        return end.read().strip() or cwd


def tree(top):
    files = {}
    for base, _, names in os.walk(top):
        for name in names:
            with open(os.path.join(base, name), "rb") as f:
                files[os.path.relpath(os.path.join(base, name), top)] = f.read()
    return files


def check(folder):
    """The problems of a lab page: a block that does not apply, or a result that is not solution/."""
    try:
        found, steps = blocks(os.path.join(folder, "README.md"))
        if any(kind == "run" for _, _, _, kind, _, _ in found):
            return []                             # commands: the gate runs the tests on their result
        with tempfile.TemporaryDirectory() as tmp:
            for last in range(1, steps + 1):
                follow(folder, os.path.join(tmp, str(last)), last)
            got, want = tree(os.path.join(tmp, str(steps))), tree(os.path.join(folder, "solution"))
    except Error as e:
        return [str(e)]
    differ = sorted(name for name in got.keys() | want.keys() if got.get(name) != want.get(name))
    return [f"{os.path.relpath(folder, ROOT)}: after step {steps}, {name} is not the same as in solution/ "
            f"(see it: diff -r {os.path.relpath(folder, ROOT)}/solution "
            f"\"$(tools/follow_lab.py {os.path.basename(os.path.dirname(os.path.dirname(folder))).split('_')[0]}/"
            f"{os.path.basename(folder)[3:].split('_')[0]})\")" for name in differ]


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("lab", help="for example ch07/1")
    parser.add_argument("step", nargs="?", type=int, help="apply steps 1 to this one (default: all)")
    parser.add_argument("-o", metavar="DIR", help="write there (must not exist)")
    parser.add_argument("--check", action="store_true")
    args = parser.parse_args()
    try:
        folder = lab_folder(args.lab)
        if args.check:
            problems = check(folder)
            if problems:
                sys.exit("\n".join(problems))
            return
        out = args.o or os.path.join(tempfile.mkdtemp(prefix="follow-"), "lab")
        if os.path.exists(out):
            raise Error(f"{out} exists already")
        follow(folder, out, args.step)
        print(out)
    except Error as e:
        sys.exit(str(e))


if __name__ == "__main__":
    main()
