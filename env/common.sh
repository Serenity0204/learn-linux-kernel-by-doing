# Settings shared by all scripts. Override any of them from the environment.
KVER=${KVER:-6.18.71}
ROOT=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
WORK=${LKD_WORK:-$HOME/lkd-work}          # kernel source, builds and images live here
LINUX=${LINUX:-$WORK/linux}
CONFIG=${CONFIG:-base}                    # base, debug, blkdebug, kcsan, bpf or virt
KBUILD=$WORK/build-$CONFIG
INITRD=$WORK/initramfs.cpio.gz
export ARCH=arm64 CROSS_COMPILE=${CROSS_COMPILE-aarch64-linux-gnu-}
