#!/usr/bin/env python3
"""Rewrites the two tables in README.md from what is in git (add new files first).

Usage: git add <unit> && python3 tools/readme_table.py && git add README.md
"""
import os
import re
import subprocess

os.chdir(os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))

# name, what it is, number of planned steps
PROJECTS = [
    ("mynvme", "从零写 NVMe 驱动", 10),
    ("tnpu-drv", "AI 加速器驱动（QEMU 里的虚拟 NPU）", 10),
    ("kscope", "基于 eBPF 的诊断工具", 10),
    ("safeboot", "嵌入式 A/B 安全更新：U-Boot、签名镜像、回滚", 10),
    ("agentbox", "容器与 AI 代码沙箱", 10),
    ("tinyvmm", "基于 KVM 的小型虚拟机", 10),
    ("jfs-lite", "带日志的文件系统", 10),
    ("xlb", "基于 XDP 的负载均衡器", 10),
]

files = subprocess.run(["git", "ls-files", "steps", "projects"], capture_output=True, text=True, check=True).stdout.split()

with open("STYLE.md", encoding="utf-8") as f:
    outline = re.search(r"^## 全书目录.*?\n+(.+)$", f.read(), re.M)[1]

rows = ["| 章 | 主题 | 状态 |", "|---|---|---|"]
for entry in outline.split("｜"):
    number, title = entry.strip().split(" ", 1)
    done = [p for p in files if re.fullmatch(rf"steps/ch{number}_[^/]+/README\.md", p)]
    state = f"[完成]({os.path.dirname(done[0])}/README.md)" if done else "写作中"
    rows.append(f"| {number} | {title} | {state} |")
chapters = "\n".join(rows)

rows = ["| 项目 | 内容 | 状态 |", "|---|---|---|"]
for name, what, total in PROJECTS:
    n = sum(bool(re.fullmatch(rf"projects/{name}/docs/step\d+/README\.md", p)) for p in files)
    link = f"(projects/{name}/README.zh.md)"
    state = f"[完成]{link}" if n >= total else f"写作中，[已有 {n}/{total} 步]{link}" if n else "计划中"
    rows.append(f"| {name} | {what} | {state} |")
projects = "\n".join(rows)

with open("README.md", encoding="utf-8") as f:
    text = f.read()
for key, table in (("chapters", chapters), ("projects", projects)):
    text, found = re.subn(rf"(<!-- {key} -->\n).*?(<!-- /{key} -->)", lambda m: m[1] + table + "\n" + m[2], text, flags=re.S)
    assert found == 1, f"README.md: no <!-- {key} --> block"
with open("README.md", "w", encoding="utf-8") as f:
    f.write(text)
