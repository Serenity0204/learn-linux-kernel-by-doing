#!/usr/bin/env python3
"""Rebuilds the call chain of lab 26/2 from the raw stack and the prologues.

Usage: unwind.py <case folder>     (report.txt, System.map, lkdx.ko)
"""
import bisect
import os
import re
import shutil
import subprocess
import sys

case = sys.argv[1]
report = open(os.path.join(case, "report.txt")).read()

# ---- symbols: the module from the report, the kernel from System.map ----
module = {name: (int(addr, 16), int(size, 16)) for addr, name, size in
          re.findall(r"lkdx map: (\w+) (\w+)\+0x0/(0x\w+)", report)}
kernel = [(int(a, 16), n) for a, _, n in
          (line.split() for line in open(os.path.join(case, "System.map")))]
starts = [a for a, _ in kernel]
stext = next(a for a, n in kernel if n == "_stext")
etext = next(a for a, n in kernel if n == "_etext")


def symbol(addr):
    """(function, offset) of a code address, or None."""
    for name, (start, size) in module.items():
        if start <= addr < start + size:
            return name, addr - start
    if stext <= addr < etext:
        start, name = kernel[bisect.bisect_right(starts, addr) - 1]
        return name, addr - start
    return None


# ---- registers and stack words ----
regs = {r.lower(): int(v, 16) for r, v in
        re.findall(r"\b(R[A-Z0-9]{1,2}): (?:\w{4}:)?([0-9a-f]{16})", report)}
stack = {}
for addr, a, b in re.findall(r"lkdx stack: (\w+): (\w+) (\w+)", report):
    stack[int(addr, 16)] = int(a, 16)
    stack[int(addr, 16) + 8] = int(b, 16)
func, off = re.search(r"RIP: 0010:(\w+)\+(0x\w+)/", report).groups()
off = int(off, 16)

# ---- the module's instructions ----
objdump = shutil.which("x86_64-linux-gnu-objdump") or "objdump"
text = subprocess.run([objdump, "-d", "--no-show-raw-insn", os.path.join(case, "lkdx.ko")],
                      capture_output=True, text=True, check=True).stdout
code = {}
for block in text.split("\n\n"):
    head = re.match(r"[0-9a-f]+ <(\w+)>:\n", block)
    if head:
        name = "lkdx_init" if head[1] == "init_module" else head[1]
        lines = re.findall(r"^\s*([0-9a-f]+):\t(.*)$", block, re.M)
        base = int(lines[0][0], 16)
        code[name] = [(int(a, 16) - base, insn.strip()) for a, insn in lines]


def prologue(name, stop):
    """What the function has done to rsp before `stop`, and before its first branch.

    Returns (bytes, pushed registers in order, instructions looked at).
    """
    depth, pushed, seen = 0, [], []
    for where, insn in code[name]:
        if where >= stop or re.match(r"(call|j|ret)", insn):
            break
        seen.append(insn)
        if m := re.match(r"push +%(\w+)", insn):
            pushed.append(m[1])
            depth += 8
        elif m := re.match(r"sub +\$(0x\w+),%rsp", insn):
            depth += int(m[1], 16)
    return depth, pushed, seen


# ---- walk up: the return address sits right above what the prologue took ----
frames = []          # from the faulting function outwards
sp = regs["rsp"]
while func != "do_one_initcall":
    depth, pushed, seen = prologue(func, off)
    slot = sp + depth
    frames.append({"func": func, "ret": slot, "pushed": pushed, "off": off})
    func, off = symbol(stack[slot])
    sp = slot + 8
chain = [f["func"] for f in frames] + [func]


CALLEE_SAVED = ("rbx", "rbp", "r12", "r13", "r14", "r15")


def copies(name, stop):
    """Which registers still hold which value, following the plain moves of a function.

    Each register starts as a value with its own name. The walk ends at `stop` or at the
    first jump: what matters here is set up before the function takes any branch.
    """
    value = {}
    for where, insn in code[name]:
        if where >= stop or re.match(r"(j|ret)", insn):
            break
        if re.match(r"(push|cmp|test)", insn):
            continue
        if re.match(r"call", insn):
            for r in ("rax", "rcx", "rdx", "rsi", "rdi", "r8", "r9", "r10", "r11"):
                value[r] = f"{r} after the call at {where:#x}"
        elif m := re.match(r"mov +%(\w+),%(\w+)$", insn):
            value[m[2]] = value.get(m[1], m[1])
        elif m := re.search(r",%(\w+)$", insn):           # anything else that writes a register
            value[m[1]] = f"made at {where:#x}"
    return value


def saved(i, value, wanted):
    """The value `wanted`, which frame i keeps in a callee-saved register."""
    reg = next((r for r in CALLEE_SAVED if value.get(r, r) == wanted), None)
    if not reg:
        sys.exit(f"{frames[i]['func']}: the value is not in a callee-saved register")
    # the next function inwards that wants the register has pushed it
    for inner in reversed(frames[:i]):
        if reg in inner["pushed"]:
            return stack[inner["ret"] - 8 * (inner["pushed"].index(reg) + 1)]
    return regs[reg]                                    # nobody did: still in the register


i = chain.index("lkdx_request")
req_id = saved(i, copies(frames[i]["func"], frames[i]["off"]), "rdi")    # rdi on entry
i = next(i for i, f in enumerate(chain) if f in ("lkdx_read", "lkdx_write"))
value = copies(frames[i]["func"], frames[i]["off"])
sector = saved(i, value, value["rdi"])                  # what it put in rdi for the call


text_words = sum(1 for v in stack.values() if symbol(v))
print(f"candidates={text_words}")
print("chain=" + " ".join(chain))
print("ret_slots=" + " ".join(f"{f['ret']:#x}" for f in frames))
print(f"req_id={req_id:#x}")
print(f"sector={sector:#x}")
