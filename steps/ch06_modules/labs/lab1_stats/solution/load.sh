# Runs inside the VM, in the folder that holds the .ko files.
#   sh load.sh load      install the modules and load lkduser with modprobe
#   sh load.sh unload    remove lkduser and what it needed
dir=/lib/modules/$(uname -r)
case $1 in
load)
	mkdir -p $dir/extra
	cp lkdstat.ko lkduser.ko $dir/extra/
	depmod -a
	modprobe lkduser
	;;
unload)
	modprobe -r lkduser
	;;
esac
