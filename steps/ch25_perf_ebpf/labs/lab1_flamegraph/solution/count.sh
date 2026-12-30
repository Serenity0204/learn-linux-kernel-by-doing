#!/bin/sh
# Usage: sh count.sh <records>
# Writes to count.txt how many times "user/load <records>" entered the write system call.
N=$1
perf stat -x, -o count.txt -e syscalls:sys_enter_write -- ./user/load "$N"
