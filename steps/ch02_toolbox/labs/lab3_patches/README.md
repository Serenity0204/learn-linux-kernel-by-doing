# Lab 02/3　做一组补丁

> **你会做出**：给内核示例 `samples/kfifo/bytestream-example.c` 的三个提交、一组带 cover letter 的补丁、一个按评审意见改出的 v2，和一次只演练不发送的 `git send-email`。  
> **难度**：★★  
> **需要先会**：git 的 `add`、`commit`、`log`；[第 02 章](../../README.md) 第 10、11 节

---

## 目标

做完之后，全部测试是这样的：

```
✓ 第 1 步：第一个提交：改动和提交说明
✓ 第 2 步：三个提交，每个都能编译，模块在虚拟机里通过
✓ 第 3 步：v1：三个补丁加 cover letter，checkpatch 干净
✓ 第 4 步：按评审意见改出 v2
✓ 第 5 步：收件人清单和 send-email 演练
```

**这个 lab 不发任何邮件。** 只用 `--dry-run`，收件人只用 `example.com`。准备脚本还把仓库的发信程序设成 `/bin/false`：就算漏了 `--dry-run`，在这个仓库里也发不出去。

---

## 准备

需要 `git send-email`（单独的包）。在仓库根目录：

```bash
sudo apt-get install -y git-email
export LKD_WORK=${LKD_WORK:-$HOME/lkd-work}   # kernel source from chapter 01
env/lab test ch02/3 1     # fails for now
```

第一次运行会把 `starter/` 复制成 `my/`。然后：

```bash
cd steps/ch02_toolbox/labs/lab3_patches/my
./setup.sh
cd repo
```

`setup.sh` 建了一个小仓库 `repo/`：里面只有那一个内核文件，路径和内核树里一样，基线提交打了标签 `base`。提交者设成了 `Your Name <you@example.com>`。下面的命令都在 `repo/` 里执行。`env/lab test` 检查的是你的 `my/`。

---

## 第 1 步　第一个提交

**做什么**：把文件里所有 `printk(KERN_xxx ...)` 改成 `pr_info()`、`pr_warn()`、`pr_err()`，提交。

**为什么**：这是最小的「一件事」改动，用来练提交说明。

**动手**：标题以 `samples: kfifo: ` 开头，不超过 75 个字符，末尾没有句号；空一行，写为什么改；用 `git commit -s` 加签名。这一步的提交里别顺手改别的。

**你应该看到**（`setup.sh` 之前）：

```
✗ 第 1 步：第一个提交：改动和提交说明
    no repo/ yet: run ./setup.sh in your lab folder
```

提交之后是 `✓ 第 1 步：第一个提交：改动和提交说明`。测试会单独编译这个提交。

---

## 第 2 步　拆成三个提交

**做什么**：再做两个独立的提交：
1. `example_init()` 现在把 `testfunc()` 的任何错误都换成 `-EIO`，改成把原值传出去。
2. 两条失败路径重复了同样的 `#ifdef` 清理代码，改成 `goto` 到一个公共标签。

**为什么**：一个提交一件事，评审者能分别判断，出问题时也能分别撤销。

**动手**：注意 `int ret;` 现在只在 `DYNAMIC` 下声明。测试把 `#if 0` 改成 `#if 1` 再编一遍，并把两种模块都放进虚拟机加载，警告当错误。用 `git add -p` 可以从一次修改里只挑一部分提交。

**你应该看到**（提交号会和你的不同）：

```
$ git log --oneline base..HEAD
4e1022f samples: kfifo: bytestream: free the fifo in one place on error
585ab90 samples: kfifo: bytestream: return the error of testfunc()
3b35af5 samples: kfifo: bytestream: use pr_*() instead of printk()
```

和 `✓ 第 2 步：三个提交，每个都能编译，模块在虚拟机里通过`。

顺便练第 3.3 节的命令：`git blame` 一下 `goto` 那几行，`git log -S'err_free' --oneline` 看是谁引入的。

---

## 第 3 步　生成 v1

**做什么**：在 `my/outgoing/v1/` 生成三个补丁和一封 cover letter，填好它的标题和正文，过 `checkpatch.pl`。

**为什么**：这就是邮件列表上别人看到的东西。

**动手**：

```bash
git format-patch --cover-letter -o ../outgoing/v1 base..HEAD
$LKD_WORK/linux/scripts/checkpatch.pl --no-tree --strict ../outgoing/v1/000[1-9]*.patch
```

`0000-cover-letter.patch` 里的 `*** SUBJECT HERE ***` 和 `*** BLURB HERE ***` 要换掉：说清整组补丁做什么、怎么测过。`--no-tree` 是因为脚本不在这个小仓库里。

**你应该看到**：`ls ../outgoing/v1`：

```
0000-cover-letter.patch
0001-samples-kfifo-bytestream-use-pr_-instead-of-printk.patch
0002-samples-kfifo-bytestream-return-the-error-of-testfun.patch
0003-samples-kfifo-bytestream-free-the-fifo-in-one-place-.patch
```

checkpatch 对每个补丁的结尾类似：

```
total: 0 errors, 0 warnings, 0 checks, 74 lines checked
```

以及 `✓ 第 3 步：v1：三个补丁加 cover letter，checkpatch 干净`。

---

## 第 4 步　评审意见和 v2

**做什么**：读 `my/review.txt`，按意见改，生成 `my/outgoing/v2/`。

**为什么**：补丁很少一次通过。改第一个提交而不弄乱后面两个，是必备功夫。

**动手**：

```bash
git tag v1                                   # remember what you sent
# edit the file
git commit -a --fixup=amend:<hash of patch 1>   # also opens its message
git rebase -i --autosquash base
git format-patch -v2 --cover-letter --range-diff=base..v1 -o ../outgoing/v2 base..HEAD
```

`--fixup=amend:` 让你同时改代码和第一个提交的说明：改完后它做的不止换 `printk`，说明要提到 `pr_fmt`。`pr_fmt` 必须定义在所有 `#include` 之前。v2 的 cover letter 里加一段以 `v2:` 开头的改动记录。`--range-diff` 会附上两版提交的差别，方便评审者。

**你应该看到**：`✓ 第 4 步：按评审意见改出 v2`

---

## 第 5 步　收件人和演练

**做什么**：用 `get_maintainer.pl` 查这组补丁该发给谁，存进 `my/maintainers.txt`；做一次 `send-email --dry-run`，输出存进 `my/dryrun.txt`。

**为什么**：发错人、漏了列表，补丁就石沉大海。

**动手**：`get_maintainer.pl` 要在内核树顶层跑，它按补丁里的路径查 `MAINTAINERS` 文件：

```bash
(cd $LKD_WORK/linux && ./scripts/get_maintainer.pl --nom --nor --no-git-fallback \
  "$OLDPWD"/../outgoing/v2/v2-000[1-9]*.patch) > ../maintainers.txt
git send-email --dry-run --confirm=never --suppress-cc=all \
  --to=maintainer@example.com --cc=list@example.com \
  ../outgoing/v2/*.patch > ../dryrun.txt
```

`--nom --nor` 只打印邮件列表，不打印人名；真要发补丁时去掉它们。演练时收件人**故意**写成 `example.com`，不要照抄查到的地址。

**你应该看到**：`maintainers.txt`：

```
linux-kernel@vger.kernel.org (open list)
```

`dryrun.txt` 里有四段，第一段开头是：

```
Dry-OK. Log says:
Sendmail: /bin/false -i maintainer@example.com list@example.com
From: Your Name <you@example.com>
To: maintainer@example.com
Cc: list@example.com
Subject: [PATCH v2 0/3] samples: kfifo: bytestream: small cleanups
```

然后是 `✓ 第 5 步：收件人清单和 send-email 演练`。

<details><summary>提示</summary>

在 `repo/` 里时，`$OLDPWD` 在子 shell 里指向 `repo/`，所以路径是 `"$OLDPWD"/../outgoing/...`。

</details>

---

## 做完了？

对照 `solution/solve.sh`，它是整套步骤的一份可运行记录。想重来：删掉 `my/repo` 和 `my/outgoing`，或 `env/lab reset ch02/3`。

## 想更进一步

- 读 `Documentation/process/submitting-patches.rst`，看 `Reviewed-by`、`Tested-by`、`Fixes` 各在什么时候加。
- 了解 `b4` 工具怎样从邮件列表取回一组补丁（本环境未试）。
- 取一份带完整历史的内核仓库，用 `git log --oneline samples/kfifo/` 看真实的提交说明是怎么写的。

回到：[第 02 章](../../README.md)
