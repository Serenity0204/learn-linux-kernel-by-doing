# Runs on your computer: builds the modules of this lab.
#   sh build.sh hello|report
# BASE    the tree of your normal lab kernel ($LKD_WORK/build-base)
# MODSIG  the tree of the kernel that this lab boots ($LKD_WORK/build-modsig)
# OLD     the Module.symvers of last month's lkdmath
set -e
here=$(pwd)

case $1 in
hello)
	# TODO(1): this tree is not the one of the kernel we boot
	KDIR=$BASE
	make -s -C "$KDIR" M="$here/hello" modules
	;;
report)
	KDIR=$MODSIG
	# TODO(2): these are the symbol versions of last month
	SYMVERS=$OLD
	make -s -C "$KDIR" M="$here/report" KBUILD_EXTRA_SYMBOLS="$SYMVERS" modules
	;;
esac
