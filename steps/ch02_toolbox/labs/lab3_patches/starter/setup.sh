#!/bin/bash
# Given: makes ./repo, a small git repository with one file of the kernel tree at its real path.
set -euo pipefail
cd "$(dirname "$0")"
LINUX=${LINUX:-${LKD_WORK:-$HOME/lkd-work}/linux}
file=samples/kfifo/bytestream-example.c
[ -f "$LINUX/$file" ] || { echo "no $LINUX/$file: set LKD_WORK (chapter 01)" >&2; exit 1; }
[ ! -e repo ] || { echo "repo/ is already there; remove it yourself to start again" >&2; exit 1; }
export GIT_CONFIG_GLOBAL=/dev/null GIT_CONFIG_SYSTEM=/dev/null

mkdir -p repo/samples/kfifo
cp "$LINUX/$file" "repo/$file"
git -C repo init -q -b main
git -C repo config user.name "Your Name"
git -C repo config user.email you@example.com
git -C repo config commit.gpgsign false
# A guard: a send without --dry-run would be handed to /bin/false and go nowhere.
git -C repo config sendemail.smtpserver /bin/false
git -C repo config sendemail.sendmailcmd /bin/false
# An identity of its own: settings of one in your global config do not apply here.
git -C repo config sendemail.identity lkd-lab
git -C repo add .
git -C repo commit -q -m "base: $file from Linux v6.18.71"
git -C repo tag base
echo "repo/ is ready: cd repo"
