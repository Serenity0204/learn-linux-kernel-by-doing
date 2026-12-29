#!/bin/bash
# Builds a static arm64 fio into $WORK/fio/fio (about half a minute). The mynvme project,
# from step 10 on, copies it into the VM.
set -euo pipefail
source "$(dirname "$0")/common.sh"
# the source tarball of the fio package of Ubuntu 24.04, from the same mirror as busybox
url=http://ports.ubuntu.com/ubuntu-ports/pool/universe/f/fio/fio_3.36.orig.tar.gz
sum=0a07354876ca4d23518f8aa88682f23866455bbd2ff2d0f055d6e4b72f156553
mkdir -p "$WORK/fio"; cd "$WORK/fio"
[ -f fio.tar.gz ] || { curl -fsSL "$url" -o fio.tar.gz.part && mv fio.tar.gz.part fio.tar.gz; }
echo "$sum  fio.tar.gz" | sha256sum -c --quiet
rm -rf src; mkdir src; tar xf fio.tar.gz -C src --strip-components=1
cd src
# fio's configure does not read CROSS_COMPILE; --disable-native: no flags of the build machine
./configure --cc="${CROSS_COMPILE}gcc" --cpu=aarch64 --build-static --disable-native > ../configure.log
make -j"$(nproc)" fio > ../build.log 2>&1 || { tail -20 ../build.log >&2; exit 1; }
cp fio ../fio
echo "fio: $WORK/fio/fio"
