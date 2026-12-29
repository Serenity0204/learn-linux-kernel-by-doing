"""Packs the built site into one HTML file, for sharing a private preview.

Usage: python tools/site/preview.py <built site> <output.html>
"""
import base64
import os
import re
import sys

site, out = sys.argv[1:3]


def read(path):
    with open(os.path.join(site, path), encoding="utf-8") as f:
        return f.read()


paths = sorted(os.path.relpath(d, site) for d, _, files in os.walk(site) if "index.html" in files and d != site)


def view_id(path):
    """ch07, ch07-lab1; for projects mynvme, mynvme-step01."""
    parts = path.split("/")
    if parts[0] == "projects":
        parts = parts[1:]
    return re.sub(r"_.*", "", parts[0]) + ("-" + re.sub(r"_.*", "", parts[-1]) if len(parts) > 1 else "")


ids = {p: view_id(p) for p in paths}


def view(path, vid=None):
    vid = vid or ids[path]
    text = re.search(r'<main id="main">(.*)</main>', read(path + "/index.html"), re.S).group(1)

    def figure(m):
        with open(os.path.join(site, path, m[1]), "rb") as f:
            return f'<div class="figure">{m[2]}src="data:image/svg+xml;base64,{base64.b64encode(f.read()).decode()}"></div>'
    text = re.sub(r'<a class="figure" href="(images/[^"]+)">(<img [^>]*?)src="[^"]+">\s*</a>', figure, text)
    text = re.sub(r'<a class="open"[^>]*>.*?</a>', "", text)
    text = re.sub(r'(id|href)="(#?)code-([^"]+)"', lambda m: f'{m[1]}="{m[2]}{vid}-{re.sub(r"[^A-Za-z0-9]+", "-", m[3])}"', text)

    def link(m):
        target = os.path.normpath(os.path.join(path, m[1]))
        if target in ids:
            return f'href="#{ids[target]}"'
        return m[0] if "://" in m[1] or m[1].startswith("#") else sys.exit(f"{path}: cannot map {m[1]}")
    text = re.sub(r'href="([^"]+)"', link, text)
    return f'<div class="view" id="view-{vid}" hidden>{text}</div>'


def home():
    """The start page of the site: the first view of the preview."""
    text = view(".", "home")
    text = re.sub(r'<a class="button" href="[^"]*">', f'<a class="button" href="#{ids[paths[0]]}">', text)
    return text


side = '<li><a href="#home" data-v="home">首页</a></li>'
for p in paths:
    full = re.search(r"<title>(.*?) - ", read(p + "/index.html"))[1]
    title = full.split(" ", 1)
    if not p.startswith("projects/"):
        number = title[0] if "/" not in p else "lab" + title[0].split("/")[1]
    elif p.count("/") == 1:
        number, title = "P", [None, title[0]]
    else:
        step = re.match(r"\S+ 第 (\d+) 步 (.*)", full)
        number, title = f"步{step[1]}", [None, step[2]]
    if p.startswith("projects/") and p.count("/") == 1:
        side += '<li><h2>Project</h2></li>'
    side += f'<li><a href="#{ids[p]}" data-v="{ids[p]}"><b>{number}</b>{title[1]}</a></li>'
side = f'<a class="brand" href="#home">Linux 内核</a><p class="tagline">动手学内核（写作中的预览）</p><ol>{side}</ol>'
page = f"""<!DOCTYPE html>
<html lang="zh-CN"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width, initial-scale=1">
<title>动手学 Linux 内核</title>
<meta name="claude:search" content="动手学 Linux 内核教程的预览：已写好的章节和分步骤的 lab，有手绘风格插图、6.18 内核源码片段、真实终端输出、面试题和练习。左侧目录在章节和 lab 之间切换。">
<style>:root{{color-scheme:light}}{read("style.css")}
.view[hidden]{{display:none}}div.figure{{margin:1.6em 0}}div.figure img{{width:100%;height:auto;display:block}}</style></head>
<body><details class="menu"><summary>目录</summary><nav aria-label="章节">{side}</nav></details><aside><nav aria-label="章节">{side}</nav></aside>
<main id="main">{home()}{"".join(view(p) for p in paths)}</main>
<script>{{const all=[...document.querySelectorAll('.view')];
function show(){{const h=decodeURIComponent(location.hash.slice(1)),el=h&&document.getElementById(h),box=(el&&el.closest('.view'))||document.getElementById('view-'+h)||all[0];
for(const v of all)v.hidden=v!==box;
for(const a of document.querySelectorAll('[data-v]'))if('view-'+a.dataset.v===box.id)a.setAttribute('aria-current','page');else a.removeAttribute('aria-current');
document.querySelector('.menu').open=false;
if(el){{const d=el.closest('details');if(d)d.open=true;el.scrollIntoView()}}else scrollTo(0,0)}}
addEventListener('hashchange',show);show()}}</script></body></html>
"""
with open(out, "w", encoding="utf-8") as f:
    f.write(page)
print(f"{len(paths)} pages, {len(page) // 1024} KB: {' '.join(ids.values())}")
