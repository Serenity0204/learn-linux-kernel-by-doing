#!/bin/sh
# Usage: sh record.sh <records>
# Profiles "user/load <records>" with call chains, into perf.data
N=$1
perf record -e cpu-clock -F 999 -g -o perf.data -- ./user/load "$N"
