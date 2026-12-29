# mynvme: an NVMe driver written from scratch

`mynvme` is a Linux PCI driver for an NVMe controller, built one testable step at a time on Linux 6.18 (arm64). The goal is a block device that a file system can be mounted on: blk-mq, one queue pair per CPU with MSI-X, timeouts and controller reset. Every step comes with code that builds on its own, a test that runs in a virtual machine, and a tutorial page. ([中文首页](README.zh.md))

**Where it stands: steps 1 to 7 of 10 are done.** The driver registers `/dev/mynvme0n1`, a blk-mq disk with one queue pair and one MSI-X vector per CPU; ext2/ext4 can be created and mounted on it. It has no command timeout or controller reset yet (step 8): a lost command blocks its caller.

It is a learning project and supports **only the controller that QEMU emulates** (`-device nvme`, PCI ID `1b36:0010`). It deliberately does not match the NVMe device class, so loading it on a real machine will not take over a disk. It is not for production.

![Architecture: userspace, the kernel module, the queues in host memory, the controller](images/arch.svg)

## Steps

| # | Step | State | Tutorial (Chinese) |
|---|---|---|---|
| 1 | Find the PCI function, map BAR0, decode `CAP` and `VS` | done | [step 1](docs/step01/README.md) |
| 2 | Disable, set up the admin queue, enable; fatal status and timeouts | done | [step 2](docs/step02/README.md) |
| 3 | Submission and completion queues, doorbells, phase bit, polled admin commands | done | [step 3](docs/step03/README.md) |
| 4 | Identify controller and namespace | done | [step 4](docs/step04/README.md) |
| 5 | I/O queue pair, PRPs, read and write sectors | done | [step 5](docs/step05/README.md) |
| 6 | blk-mq and a gendisk, one interrupt vector | done | [step 6](docs/step06/README.md) |
| 7 | MSI-X, one queue pair per CPU | done | [step 7](docs/step07/README.md) |
| 8 | Command timeout, abort, controller reset | planned | |
| 9 | Polled I/O, tracepoints | planned | |
| 10 | fio, fault injection, mount ext4 | planned | |

## Code (after step 7)

The sources of the finished step 7 are in [`src/step07`](src/step07).

| File | Contents |
|---|---|
| `pci.c` | PCI ID table, `probe` and `remove` with their error paths, DMA constraints |
| `ctrl.c` | the `CC`/`CSTS` handshake, and giving up on a controller so that it does no more DMA |
| `queue.c` | queue memory, doorbells, submit, poll; the same code for the admin and the I/O queues |
| `admin.c`, `identify.c` | one admin command at a time; Identify Controller and Identify Namespace |
| `ioq.c` | number of queues, create and delete I/O queues, MSI-X vectors |
| `prp.c` | PRP1, PRP2 and PRP lists for a DMA mapped scatterlist |
| `io.c` | blk-mq: `queue_rq`, the interrupt handler, completion, the gendisk, CPU to queue mapping |
| `regs.h` | the register accesses that fault injection can tamper with |
| `debugfs.c` | decoded registers, the Identify data, a way to send an admin command by hand |

`src/step00` is the skeleton, `src/stepNN` is the code after step NN, and `src/startNN` holds the given files and empty stubs of step NN. What a reader writes is marked `TODO(step)`.

Choices worth asking about:

- **DMA is allowed only after the controller has been stopped.** A controller left enabled by firmware or a crashed kernel may still hold queue addresses that now point at other data, so `pci_set_master()` comes after `CC.EN=0`. (The Linux `nvme` driver enables bus mastering first.)
- **No memory is freed under a running device.** Error paths and `remove` stop the controller or clear bus mastering before queues and buffers are released. A command that times out while its caller owns the buffer (admin commands) kills the controller first.
- **Removal order.** `del_gendisk()` comes first: it writes back dirty data and freezes the queue until requests in flight are done, which needs live queues and interrupts. Only then are the queues deleted, the interrupts freed and the tag set released.
- **The command identifier is the blk-mq tag.** The identifier in a completion comes from the device, so the request found for it must be in flight.
- **Queue mapping follows interrupt affinity** (`blk_mq_map_hw_queues()` with the admin vector skipped), so a completion interrupts a CPU that the queue serves.
- **DMA constraints.** `dma_set_min_align_mask()` makes a bounce buffer keep the offset within the page, which PRPs depend on; without it, writes corrupt data silently under `swiotlb=force`. The largest request is also capped by `dma_max_mapping_size()`: under `swiotlb=force` a 256 KiB request could otherwise never be mapped and was retried forever.
- **Barriers:** `writel()` on the submission doorbell orders the queue entry before the MMIO write; `dma_rmb()` after the phase check orders it before the reads of the rest of the completion.

## Build and run

On Ubuntu, from the root of the repository (the first three commands are needed once):

```bash
env/setup.sh                          # packages: cross compiler, QEMU, ...
env/build-kernel.sh                   # fetches and builds Linux 6.18
env/make-rootfs.sh                    # a small busybox initramfs

env/project test mynvme 7 --solution  # steps 1-7, in a VM with one emulated NVMe disk
env/project shell mynvme 7 --solution # a shell in that VM; then: insmod mynvme.ko
```

To write it yourself, leave out `--solution`: your copy is in `projects/mynvme/my/`. `env/project reset mynvme 1` creates it from the skeleton, and `env/project start mynvme N` (from step 4 on) adds what step N hands you, keeping your code.

In the VM:

```
# insmod mynvme.ko
# grep . /sys/block/mynvme0n1/mq/*/cpu_list
/sys/block/mynvme0n1/mq/0/cpu_list:0
/sys/block/mynvme0n1/mq/1/cpu_list:1
/sys/block/mynvme0n1/mq/2/cpu_list:2
/sys/block/mynvme0n1/mq/3/cpu_list:3
# mke2fs /dev/mynvme0n1 >/dev/null; mkdir /tmp/m; mount -t ext4 /dev/mynvme0n1 /tmp/m
```

## How it is tested

The test ([`tests/test.sh`](tests/test.sh)) does not take the driver's word for the state of the hardware.

- **Independent register reads.** A small program maps BAR0 through sysfs (`resource0`) and compares `CAP`, `VS`, `CC`, `CSTS`, `AQA`, `ASQ`, `ACQ` with what should be there.
- **A dirty controller.** Before loading the driver, the test leaves the controller enabled and in fatal status, as broken firmware might. A driver that does not disable it first fails.
- **Fault injection** through a module parameter: registers reading as all ones (device gone), a controller that never becomes ready (the driver gives up after about 8 s: `CAP.TO` plus 500 ms), a misaligned queue address (fatal status), a lost doorbell (command timeout).
- **Wrap-around.** 100 commands in a row through a 32-entry queue.
- **Data, checked without the driver.** The disk image behind the emulated controller is visible inside the VM, so what the driver writes is compared with the file, and data put into the file is read back through the driver. Sizes and in-page offsets cover one PRP, two PRPs and PRP lists, up to 256 KiB.
- **Block layer.** Direct and buffered I/O, `fsync`, a file system across a reload, and unbinding the driver while four processes read and write, and with dirty data in the page cache.
- **Interrupts.** A read pinned to each CPU must count only on the interrupt of that CPU's queue, with one queue per CPU and with two queues.
- **Debug kernel.** The same tests with KASAN, lockdep, kmemleak and the DMA API debugging checks, with a clean log: `env/build-kernel.sh blkdebug`, then `CONFIG=debug env/project test mynvme 7 --solution`. It lacks `CONFIG_DEBUG_KOBJECT_RELEASE`: in Linux 6.18.71 `disk_release()` frees a `gendisk` while the delayed release of its embedded `queue/` kobject is pending, so KASAN reports a use-after-free for any removed disk (reproduced with the in-tree `zram`; see [step 6](docs/step06/README.md)).

Not covered:

- Real hardware. The behaviour described here was checked against the Linux driver and QEMU, not clause by clause against the NVMe specification.
- A command timeout on an I/O queue of the block device, and a controller that disappears under load: there is no `.timeout` handler until step 8. The same holds for requests in flight when an admin command times out and the controller is disabled.
- `swiotlb=force`: checked by hand, not part of the automated test.
- Whether `.map_queues` is there: with one set of vectors the block layer's default mapping is identical, so no test can see it.
- One namespace (NSID 1), no metadata, no SGLs, no discard or write zeroes, no hot plug or asynchronous events.
- Waiting for `CSTS.RDY` to drop after a disable: QEMU changes it immediately, so a driver that skips the wait also passes.
- Shutdown notification (`CC.SHN`), suspend, PCI error recovery and reset handlers. After a function-level reset under the loaded driver the next command times out, and the driver has to be reloaded.
- Performance: nothing has been measured.

## License and references

GPL-2.0 (see the SPDX line in each source file). The design was compared with the Linux driver in `drivers/nvme/host` (GPL-2.0); no code was copied from it. Register names and constants come from `include/linux/nvme.h`.
