#!/bin/bash
# Reference solution: the commands of all the steps, run from the lab folder.
set -euo pipefail
cd "$(dirname "$0")"
export GIT_CONFIG_GLOBAL=/dev/null GIT_CONFIG_SYSTEM=/dev/null
LINUX=${LINUX:-${LKD_WORK:-$HOME/lkd-work}/linux}
file=samples/kfifo/bytestream-example.c

# replace <old> <new> in the sample, every occurrence
replace() {
  python3 -I - "repo/$file" "$1" "$2" <<'PY'
import sys
path, old, new = sys.argv[1:]
text = open(path).read()
assert old in text, old
open(path, "w").write(text.replace(old, new))
PY
}
commit() { git -C repo commit -q -s -a -F -; }

./setup.sh > /dev/null

# step 1
replace 'printk(KERN_INFO ' 'pr_info('
replace 'printk(KERN_WARNING ' 'pr_warn('
replace 'printk(KERN_ERR ' 'pr_err('
commit <<'MSG'
samples: kfifo: bytestream: use pr_*() instead of printk()

The pr_*() helpers are shorter and carry the log level in their name.

The log levels stay the same.
MSG

# step 2
replace '	if (testfunc() < 0) {
#ifdef DYNAMIC
		kfifo_free(&test);
#endif
		return -EIO;
	}
' '	ret = testfunc();
	if (ret < 0) {
#ifdef DYNAMIC
		kfifo_free(&test);
#endif
		return ret;
	}
'
replace '#ifdef DYNAMIC
	int ret;

	ret = kfifo_alloc' '	int ret;

#ifdef DYNAMIC
	ret = kfifo_alloc'
commit <<'MSG'
samples: kfifo: bytestream: return the error of testfunc()

example_init() replaces whatever testfunc() returns with -EIO. Pass the
value on, so that a future failure other than -EIO is not hidden.
MSG
replace '	if (ret < 0) {
#ifdef DYNAMIC
		kfifo_free(&test);
#endif
		return ret;
	}
' '	if (ret < 0)
		goto err_free;
'
replace '	if (proc_create(PROC_FIFO, 0, NULL, &fifo_proc_ops) == NULL) {
#ifdef DYNAMIC
		kfifo_free(&test);
#endif
		return -ENOMEM;
	}
	return 0;
}' '	if (!proc_create(PROC_FIFO, 0, NULL, &fifo_proc_ops)) {
		ret = -ENOMEM;
		goto err_free;
	}
	return 0;

err_free:
#ifdef DYNAMIC
	kfifo_free(&test);
#endif
	return ret;
}'
commit <<'MSG'
samples: kfifo: bytestream: free the fifo in one place on error

Both failure paths of example_init() repeat the same #ifdef block. Jump
to a common label instead, as described in the "Centralized exiting of
functions" section of the coding style.
MSG

# step 3
git -C repo format-patch -q --cover-letter -o ../outgoing/v1 base..HEAD
cover() {  # cover <file> <blurb>
  python3 -I - "$1" "$2" <<'PY'
import sys
path, blurb = sys.argv[1:]
text = open(path).read()
text = text.replace("*** SUBJECT HERE ***", "samples: kfifo: bytestream: small cleanups")
text = text.replace("*** BLURB HERE ***", blurb)
open(path, "w").write(text)
PY
}
blurb='Three small cleanups of the byte stream sample: pr_*() helpers, keep the
error code of testfunc(), and one error path in example_init().

Built and loaded on arm64, with and without DYNAMIC.'
cover outgoing/v1/0000-cover-letter.patch "$blurb"

# step 4
git -C repo tag v1
replace '#include <linux/init.h>' '#define pr_fmt(fmt) KBUILD_MODNAME ": " fmt

#include <linux/init.h>'
# "amend:" also lets us update the message of patch 1
GIT_EDITOR="sed -i 's/^The log levels stay the same\.$/Define pr_fmt() so that every message names the module.\nThe log levels stay the same./'" \
  git -C repo commit -q -a --fixup=amend:v1~2
GIT_SEQUENCE_EDITOR=: git -C repo rebase -q -i --autosquash base
git -C repo format-patch -q -v2 --cover-letter --range-diff=base..v1 -o ../outgoing/v2 base..HEAD
cover outgoing/v2/v2-0000-cover-letter.patch "$blurb

v2:
 - patch 1: add pr_fmt() so that messages name the module (A Reviewer)"

# step 5
(cd "$LINUX" && ./scripts/get_maintainer.pl --nom --nor --no-git-fallback \
  "$OLDPWD"/outgoing/v2/v2-000[1-3]*.patch) > maintainers.txt
git -C repo send-email --dry-run --confirm=never --suppress-cc=all \
  --to=maintainer@example.com --cc=list@example.com "$PWD"/outgoing/v2/*.patch > dryrun.txt
