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
	/*
	 * TODO(2): store one byte, 'h', to the console and spin ("b .").
	 * TODO(3): print "hello from EL1", taking the digit from CurrentEL.
	 * TODO(4): read bytes from the input register, echo them in upper case
	 *          until you get 0.
	 * TODO(5): switch off with the PSCI call SYSTEM_OFF (hvc #0).
	 */
	"	b	.\n"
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
	/*
	 * TODO(1): open /dev/kvm, check the API version, create a VM, mmap
	 * RAM_SIZE bytes, copy the guest program there, register it at
	 * RAM_BASE, and report on stderr:
	 * "kvm api 12, N bytes of guest code at 0x80000000"
	 */
	(void)vm;
}

/* Step 2: one vCPU, about to execute the first instruction of the program. */
static void create_vcpu(struct vm *vm)
{
	/*
	 * TODO(2): create vCPU 0, initialise it with the preferred target and
	 * the PSCI feature, set its PC, map struct kvm_run.
	 */
	(void)vm;
}

/* Steps 3 and 4: the console device. */
static void console(struct kvm_run *run)
{
	/*
	 * TODO(3): a write to CON_OUT prints the byte.
	 * TODO(4): a read from CON_IN gets the next byte of stdin (0 at the end).
	 */
	(void)run;
}

/* The run loop. Returns when the guest switches itself off. */
static void run_vcpu(struct vm *vm)
{
	/*
	 * TODO(2): KVM_RUN once; if the reason is KVM_EXIT_MMIO, handle it.
	 * TODO(3): make it a loop.
	 * TODO(5): leave the loop on KVM_EXIT_SYSTEM_EVENT (shutdown) and
	 * report "guest is off after N MMIO exits" on stderr.
	 */
	(void)vm, (void)console;
}

/* Step 5: give everything back, in the reverse order. */
static void destroy(struct vm *vm)
{
	/* TODO(5): undo create_vcpu() and create_vm(), in reverse order */
	(void)vm;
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
