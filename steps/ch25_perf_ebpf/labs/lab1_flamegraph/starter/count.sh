#!/bin/sh
# Usage: sh count.sh <records>
# Must write to count.txt how many times "user/load <records>" entered the write system call.
# TODO(1): one perf stat command. It has to write machine readable output to count.txt.
N=$1
: > count.txt
