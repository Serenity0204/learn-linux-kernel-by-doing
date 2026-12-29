# mynvme: an NVMe driver written from scratch

`mynvme` is a Linux PCI driver for an NVMe controller, built one testable step at a time on Linux 6.18 (arm64). The goal is a block device that a file system can be mounted on: blk-mq, one queue pair per CPU with MSI-X, timeouts and controller reset. Every step comes with code that builds on its own, a test that runs in a virtual machine, and a tutorial page. ([中文首页](README.zh.md))

**Where it stands: steps 1 to 3 of 10 are done.** The driver brings the controller up and exchanges admin commands with it. It does not read or write the disk yet.

It is a learning project and supports **only the controller that QEMU emulates** (`-device nvme`, PCI ID `1b36:0010`). It deliberately does not match the NVMe device class, so loading it on a real machine will not take over a disk. It is not for production.

![Architecture: userspace, the kernel module, the queues in host memory, the controller](images/arch.svg)

## Steps

| # | Step | State | Tutorial (Chinese) |
|---|---|---|---|
| 1 | Find the PCI function, map BAR0, decode `CAP` and `VS` | done | [step 1](docs/step01/README.md) |
| 2 | Disable, set up the admin queue, enable; fatal status and timeouts | done | [step 2](docs/step02/README.md) |
| 3 | Submission and completion queues, doorbells, phase bit, polled admin commands | done | [step 3](docs/step03/README.md) |
| 4 | Identify controller and namespace | planned | |
| 5 | I/O queue pair, PRPs, read and write one sector | planned | |
| 6 | blk-mq and a gendisk, one interrupt vector | planned | |
| 7 | MSI-X, one queue pair per CPU | planned | |
| 8 | Command timeout, abort, controller reset | planned | |
| 9 | Polled I/O, tracepoints | planned | |
| 10 | fio, fault injection, mount ext4 | planned | |

## Code (after step 3)

The sources of the finished step 3 are in [`src/step03`](src/step03).

| File | Contents |
|---|---|
| `pci.c` | PCI ID table, `probe` and `remove` with their error paths |
| `ctrl.c` | the `CC`/`CSTS` handshake: disable, enable, waiting with the timeout from `CAP.TO` |
| `queue.c` | queue memory, doorbells, submit, poll; written to serve the I/O queues later |
| `admin.c` | one admin command at a time; on a timeout the controller is disabled so that it cannot DMA into reused memory |
| `regs.h` | the register accesses that fault injection can tamper with |
| `debugfs.c` | decoded registers and a way to send a command by hand |

`src/step00` is the skeleton with `TODO`s, `src/stepNN` is the code after step NN.

Choices worth asking about:

- **DMA is allowed only after the controller has been stopped.** A controller left enabled by firmware or a crashed kernel may still hold queue addresses that now point at other data, so `pci_set_master()` comes after `CC.EN=0`. (The Linux `nvme` driver enables bus mastering first.)
- **No memory is freed under a running device.** Every error path and `remove` clear bus mastering before devres releases the queues, whether or not the disable succeeded.
- **A command timeout is fatal for the queue.** The driver stops the controller instead of just returning, because the command may still complete later. Recovery by reset is step 8.
- **Barriers:** `writel()` on the submission doorbell orders the queue entry before the MMIO write; `dma_rmb()` after the phase check orders it before the reads of the rest of the completion.

## Build and run

On Ubuntu, from the root of the repository (the first three commands are needed once):

```bash
env/setup.sh                          # packages: cross compiler, QEMU, ...
env/build-kernel.sh                   # fetches and builds Linux 6.18
env/make-rootfs.sh                    # a small busybox initramfs

env/project test mynvme 3 --solution  # steps 1-3, in a VM with one emulated NVMe disk
env/project shell mynvme 3 --solution # a shell in that VM; then: insmod mynvme.ko
```

To write it yourself, leave out `--solution`: your copy is in `projects/mynvme/my/`, starting from the skeleton.

In the VM:

```
# insmod mynvme.ko
# cd /sys/kernel/debug/mynvme/0000:00:05.0
# echo '0x0a 7' > admin_cmd; cat admin_cmd      # Get Features: number of queues
status=0x0 result=0x30003 ok=1
```

## How it is tested

The test ([`tests/test.sh`](tests/test.sh)) does not take the driver's word for the state of the hardware.

- **Independent register reads.** A small program maps BAR0 through sysfs (`resource0`) and compares `CAP`, `VS`, `CC`, `CSTS`, `AQA`, `ASQ`, `ACQ` with what should be there.
- **A dirty controller.** Before loading the driver, the test leaves the controller enabled and in fatal status, as broken firmware might. A driver that does not disable it first fails.
- **Fault injection** through a module parameter: registers reading as all ones (device gone), a controller that never becomes ready (the driver gives up after about 8 s: `CAP.TO` plus 500 ms), a misaligned queue address (fatal status), a lost doorbell (command timeout).
- **Wrap-around.** 100 commands in a row through a 32-entry queue.
- **Debug kernel.** The same tests on a kernel with KASAN, lockdep and the DMA API debugging checks, with a clean log: `env/build-kernel.sh debug`, then `CONFIG=debug env/project test mynvme 3 --solution`.

Not covered:

- Real hardware. The behaviour described here was checked against the Linux driver and QEMU, not clause by clause against the NVMe specification.
- Waiting for `CSTS.RDY` to drop after a disable: QEMU changes it immediately, so a driver that skips the wait also passes.
- Shutdown notification (`CC.SHN`), suspend, PCI error recovery and reset handlers. After a function-level reset under the loaded driver the next command times out, and the driver has to be reloaded.
- Performance: nothing has been measured, there is no I/O path yet.

## License and references

GPL-2.0 (see the SPDX line in each source file). The design was compared with the Linux driver in `drivers/nvme/host` (GPL-2.0); no code was copied from it. Register names and constants come from `include/linux/nvme.h`.
