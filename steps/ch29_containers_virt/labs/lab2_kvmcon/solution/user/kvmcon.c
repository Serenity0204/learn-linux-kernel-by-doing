// SPDX-License-Identifier: GPL-2.0
/*
 * kvmcon: the smallest useful virtual machine. One VM, one vCPU, 64 KiB of
 * memory and one device, a console that is nothing but KVM_EXIT_MMIO.
 *
 * guest physical  0x09000000  write: print a byte
 *                 0x09000004  read:  next input byte, 0 at end of input
 *                 0x80000000  memory, the guest starts here
 */
#include <err.h>
#include <fcntl.h>
#include <linux/kvm.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>

#define CON_OUT		0x09000000UL
#define CON_IN		0x09000004UL
#define RAM_BASE	0x80000000UL
#define RAM_SIZE	0x10000UL

/*
 * The guest program. It runs at EL1 with the MMU off, so it may only use
 * PC-relative addresses (adr, not =label).
 */
asm(".pushsection .rodata\n"
	".balign 4\n"
	/* global: a local label referenced from C is resolved wrongly here */
	".globl guest_start, guest_end\n"
	"guest_start:\n"
	"	mov	x1, #0x09000000\n"
	/* print the banner */
	"	adr	x2, banner\n"
	"1:	ldrb	w3, [x2], #1\n"
	"	cbz	w3, 2f\n"
	"	strb	w3, [x1]\n"
	"	b	1b\n"
	/* which exception level am I at? */
	"2:	mrs	x3, CurrentEL\n"
	"	lsr	x3, x3, #2\n"
	"	add	w3, w3, #'0'\n"
	"	strb	w3, [x1]\n"
	"	mov	w3, #'\\n'\n"
	"	strb	w3, [x1]\n"
	/* echo the input in upper case */
	"3:	ldr	w3, [x1, #4]\n"
	"	cbz	w3, 5f\n"
	"	sub	w4, w3, #'a'\n"
	"	cmp	w4, #25\n"
	"	b.hi	4f\n"
	"	sub	w3, w3, #32\n"
	"4:	strb	w3, [x1]\n"
	"	b	3b\n"
	/* PSCI SYSTEM_OFF, function number 0x84000008 */
	"5:	mov	w0, #0x84000000\n"
	"	movk	w0, #0x0008\n"
	"	hvc	#0\n"
	"	b	.\n"
	"banner:	.asciz	\"hello from EL\"\n"
	"guest_end:\n"
	".popsection\n");

extern const char guest_start[], guest_end[];

struct vm {
	int kvm, vm, vcpu;
	void *ram;
	struct kvm_run *run;
	long run_size;
};

/* Step 1: a VM with one piece of memory that holds the guest program. */
static void create_vm(struct vm *vm)
{
	struct kvm_userspace_memory_region region = {
		.guest_phys_addr = RAM_BASE,
		.memory_size = RAM_SIZE,
	};
	int api;

	vm->kvm = open("/dev/kvm", O_RDWR | O_CLOEXEC);
	if (vm->kvm < 0)
		err(1, "open /dev/kvm");
	api = ioctl(vm->kvm, KVM_GET_API_VERSION, 0);
	if (api != KVM_API_VERSION)
		errx(1, "KVM API %d, expected %d", api, KVM_API_VERSION);
	vm->vm = ioctl(vm->kvm, KVM_CREATE_VM, 0);
	if (vm->vm < 0)
		err(1, "KVM_CREATE_VM");

	vm->ram = mmap(NULL, RAM_SIZE, PROT_READ | PROT_WRITE,
		       MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
	if (vm->ram == MAP_FAILED)
		err(1, "mmap guest memory");
	memcpy(vm->ram, guest_start, guest_end - guest_start);
	region.userspace_addr = (uintptr_t)vm->ram;
	if (ioctl(vm->vm, KVM_SET_USER_MEMORY_REGION, &region))
		err(1, "KVM_SET_USER_MEMORY_REGION");
	fprintf(stderr, "kvm api %d, %td bytes of guest code at %#lx\n",
		api, guest_end - guest_start, RAM_BASE);
}

/* Step 2: one vCPU, about to execute the first instruction of the program. */
static void create_vcpu(struct vm *vm)
{
	struct kvm_vcpu_init init;
	uint64_t pc = RAM_BASE;
	struct kvm_one_reg reg = {
		.id = KVM_REG_ARM64 | KVM_REG_SIZE_U64 | KVM_REG_ARM_CORE |
		      KVM_REG_ARM_CORE_REG(regs.pc),
		.addr = (uintptr_t)&pc,
	};

	vm->vcpu = ioctl(vm->vm, KVM_CREATE_VCPU, 0);
	if (vm->vcpu < 0)
		err(1, "KVM_CREATE_VCPU");
	/* which CPU model to emulate: the one that fits this host */
	if (ioctl(vm->vm, KVM_ARM_PREFERRED_TARGET, &init))
		err(1, "KVM_ARM_PREFERRED_TARGET");
	/* let KVM answer PSCI calls, so the guest can switch itself off */
	init.features[0] |= 1U << KVM_ARM_VCPU_PSCI_0_2;
	if (ioctl(vm->vcpu, KVM_ARM_VCPU_INIT, &init))
		err(1, "KVM_ARM_VCPU_INIT");
	if (ioctl(vm->vcpu, KVM_SET_ONE_REG, &reg))
		err(1, "set pc");

	/* the page where the kernel says why KVM_RUN came back */
	vm->run_size = ioctl(vm->kvm, KVM_GET_VCPU_MMAP_SIZE, 0);
	if (vm->run_size < 0)
		err(1, "KVM_GET_VCPU_MMAP_SIZE");
	vm->run = mmap(NULL, vm->run_size, PROT_READ | PROT_WRITE, MAP_SHARED,
		       vm->vcpu, 0);
	if (vm->run == MAP_FAILED)
		err(1, "mmap kvm_run");
}

/* Steps 3 and 4: the console device. */
static void console(struct kvm_run *run)
{
	if (run->mmio.phys_addr == CON_OUT && run->mmio.is_write) {
		if (write(STDOUT_FILENO, run->mmio.data, 1) != 1)
			err(1, "write");
	} else if (run->mmio.phys_addr == CON_IN && !run->mmio.is_write) {
		unsigned char c = 0;

		if (read(STDIN_FILENO, &c, 1) < 0)
			err(1, "read");
		/* the next KVM_RUN puts this into the guest's register */
		memset(run->mmio.data, 0, sizeof(run->mmio.data));
		run->mmio.data[0] = c;
	} else {
		errx(1, "guest touched %#llx, nothing is there",
		     run->mmio.phys_addr);
	}
}

/* The run loop. Returns when the guest switches itself off. */
static void run_vcpu(struct vm *vm)
{
	long mmio = 0;

	for (;;) {
		if (ioctl(vm->vcpu, KVM_RUN, 0))
			err(1, "KVM_RUN");
		switch (vm->run->exit_reason) {
		case KVM_EXIT_MMIO:
			mmio++;
			console(vm->run);
			break;
		case KVM_EXIT_SYSTEM_EVENT:
			if (vm->run->system_event.type != KVM_SYSTEM_EVENT_SHUTDOWN)
				errx(1, "system event %u",
				     vm->run->system_event.type);
			fprintf(stderr, "guest is off after %ld MMIO exits\n",
				mmio);
			return;
		default:
			errx(1, "unexpected exit reason %u",
			     vm->run->exit_reason);
		}
	}
}

/* Step 5: give everything back, in the reverse order. */
static void destroy(struct vm *vm)
{
	munmap(vm->run, vm->run_size);
	close(vm->vcpu);
	close(vm->vm);
	munmap(vm->ram, RAM_SIZE);
	close(vm->kvm);
}

int main(void)
{
	struct vm vm;

	create_vm(&vm);
	create_vcpu(&vm);
	run_vcpu(&vm);
	destroy(&vm);
	return 0;
}
