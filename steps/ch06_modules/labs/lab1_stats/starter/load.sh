# Runs inside the VM, in the folder that holds the .ko files.
#   sh load.sh load      install the modules and load lkduser with modprobe
#   sh load.sh unload    remove lkduser and what it needed
dir=/lib/modules/$(uname -r)
case $1 in
load)
	# TODO(6): install both .ko files under $dir, then load lkduser only
	echo "load.sh: not written yet"
	exit 1
	;;
unload)
	# TODO(6): remove lkduser and lkdstat with one command
	exit 1
	;;
esac
