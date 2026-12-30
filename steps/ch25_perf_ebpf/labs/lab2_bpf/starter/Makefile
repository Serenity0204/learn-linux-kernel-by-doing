# Builds the BPF programs and their loaders on your computer (env/lab calls this).
#   x.bpf.c  --clang-->  x.bpf.o  --bpftool-->  x.skel.h  --gcc-->  x (arm64, loads x.bpf.o)
# The libraries and bpftool come from the root file system of the VM.
SYSROOT ?= $(dir $(KBUILD))ubuntu-arm64
BPFTOOL := qemu-aarch64-static -L $(SYSROOT) $(firstword $(wildcard $(SYSROOT)/usr/lib/linux-tools-*/bpftool))
LIBDIR := $(SYSROOT)/usr/lib/aarch64-linux-gnu
APPS := spawnwatch reject
.DELETE_ON_ERROR:

all: $(APPS)

$(LIBDIR)/libbpf.a:
	@echo "no $@: run env/make-ubuntu-rootfs.sh" >&2; false

# every type of the running kernel, taken from its BTF
vmlinux.h: $(KBUILD)/vmlinux $(LIBDIR)/libbpf.a
	$(BPFTOOL) btf dump file $< format c > $@

# -g: without it there is no BTF, and no CO-RE
%.bpf.o: %.bpf.c vmlinux.h $(wildcard *.h)
	clang -g -O2 -Wall -target bpf -D__TARGET_ARCH_arm64 -I. -idirafter $(SYSROOT)/usr/include -c $< -o $@

%.skel.h: %.bpf.o
	$(BPFTOOL) gen skeleton $< name $*_bpf > $@

$(APPS): %: %.c %.skel.h
	$(CROSS_COMPILE)gcc -O2 -Wall -I. -idirafter $(SYSROOT)/usr/include $< -o $@ \
		$(LIBDIR)/libbpf.a $(LIBDIR)/libelf.so $(LIBDIR)/libz.so -Wl,-rpath-link,$(LIBDIR)
.PRECIOUS: %.bpf.o %.skel.h
