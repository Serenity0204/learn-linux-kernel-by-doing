# mynvme: an NVMe driver written from scratch

`mynvme` is a Linux PCI block driver for an NVMe controller, written on Linux 6.18 (arm64) in ten steps that each build and are tested on their own. It registers a disk that ext4 runs on, with one queue pair and MSI-X vector per CPU, optional polled queues, and recovery from lost commands: abort, controller reset, requeue, and giving up cleanly when the controller stays silent. ([中文首页](README.zh.md))

It is a learning project and supports **only the controller that QEMU emulates** (`-device nvme`, PCI ID `1b36:0010`). It deliberately does not match the NVMe device class, so loading it on a real machine will not take over a disk. It is not for production.

![Architecture: userspace, the kernel module, the queues in host memory, the controller](images/arch.svg)

## What it does

| Area | Implemented |
|---|---|
| Controller | PCI probe/remove, `CC`/`CSTS` handshake, admin queue, Identify |
| Data path | blk-mq, PRP1/PRP2/PRP lists, streaming DMA, flush and FUA, per-CPU queue pairs with MSI-X affinity |
| Polling | separate queue pairs without interrupts for io_uring `IOPOLL` (`poll_queues=N`) |
| Errors | a controller state machine (live, resetting, dead); timeout handler: reap the CQ, Abort, reset and requeue; give up with every request ended |
| Observability | tracepoints `mynvme:mynvme_setup` and `mynvme_complete`, debugfs registers, Identify data and recovery counters |

About 1,800 lines of C in [`src/step10`](src/step10), and about 1,400 lines of tests.

| File | Contents |
|---|---|
| `pci.c` | PCI ID table, `probe` and `remove` with their error paths, DMA constraints |
| `ctrl.c` | enable, disable, stopping a controller so that it does no more DMA |
| `queue.c`, `admin.c`, `identify.c` | rings and doorbells; admin commands; Identify |
| `ioq.c`, `prp.c` | I/O queues and vectors, also after a reset; PRPs |
| `io.c` | blk-mq: submit, interrupt, poll, completion, timeout and abort, queue mapping |
| `reset.c` | the one work item that recovers or buries the controller |
| `mynvme_trace.h`, `debugfs.c`, `regs.h` | tracepoints; debugfs and fault injection |

## Steps

| # | Step | Tutorial (Chinese) |
|---|---|---|
| 1 | Find the PCI function, map BAR0, decode `CAP` and `VS` | [step 1](docs/step01/README.md) |
| 2 | Disable, set up the admin queue, enable; fatal status and timeouts | [step 2](docs/step02/README.md) |
| 3 | Submission and completion queues, doorbells, phase bit, polled admin commands | [step 3](docs/step03/README.md) |
| 4 | Identify controller and namespace | [step 4](docs/step04/README.md) |
| 5 | I/O queue pair, PRPs, read and write sectors | [step 5](docs/step05/README.md) |
| 6 | blk-mq and a gendisk, one interrupt vector | [step 6](docs/step06/README.md) |
| 7 | MSI-X, one queue pair per CPU | [step 7](docs/step07/README.md) |
| 8 | Command timeout, abort, controller reset | [step 8](docs/step08/README.md) |
| 9 | Polled I/O, tracepoints | [step 9](docs/step09/README.md) |
| 10 | fio verification, fault injection, ext4, measurements | [step 10](docs/step10/README.md) |

## Design choices worth asking about

- **DMA is allowed only after the controller has been stopped.** A controller left enabled by firmware or a crashed kernel may still hold queue addresses, so `pci_set_master()` comes after `CC.EN=0`. (The Linux `nvme` driver enables bus mastering first.)
- **Nothing is unmapped under a running device.** A reset quiesces the queues, waits for the timeout handler, stops the controller (or cuts bus mastering), reaps what had completed, and only then unmaps and requeues.
- **Every request ends exactly once.** CQ entries are consumed only under `cq_lock`; after the controller has stopped, `reset_work` is the only one that touches requests, and it skips the completed ones.
- **No endless recovery.** A request that times out again after a reset makes the driver give up; so does a failed admin command.
- **Removal with a lost command.** `del_gendisk()` waits for requests in flight, so recovery stays enabled during it and is disabled right after, before the disk is freed.
- **DMA constraints.** `dma_set_min_align_mask()` makes a bounce buffer keep the offset within the page, which PRPs depend on. The largest request is also capped by `dma_max_mapping_size()`: under `swiotlb=force` a 256 KiB request could otherwise never be mapped and was retried forever.
- **Queue mapping follows interrupt affinity** (`blk_mq_map_hw_queues()` with the admin vector skipped).

## Build and run

On Ubuntu, from the root of the repository (the first four commands are needed once):

```bash
env/setup.sh                          # packages: cross compiler, QEMU, ...
env/build-kernel.sh                   # fetches and builds Linux 6.18
env/make-rootfs.sh                    # a small busybox initramfs
env/make-fio.sh                       # a static arm64 fio (step 10)

env/project test mynvme 10 --solution  # all tests, in VMs with one emulated NVMe disk
env/project shell mynvme 10 --solution # a shell in the VM; then: insmod mynvme.ko
```

To write it yourself, leave out `--solution`: your copy is in `projects/mynvme/my/`. `env/project reset mynvme 1` creates it from the skeleton, and `env/project start mynvme N` (from step 4 on) adds what step N hands you, keeping your code. `src/stepNN` is the code after step NN.

## How it is tested

[`tests/test.sh`](tests/test.sh) does not take the driver's word for anything it can check from outside: registers are read through sysfs `resource0`, data is compared with the image file behind the emulated disk, and recovery counters must match the injected faults one by one.

- **20 fault-injection scenarios:** device reading as all ones, a controller that never becomes ready, a misaligned queue address, lost admin and I/O doorbells, a lost interrupt, one lost command (idle, under load, on a polled queue, during unbind, under ext4, under fio verification with interrupt queues and with polled queues), every command lost (idle and under load), a controller that stops listening, an admin timeout while I/O is in flight, a controller dying under a mounted ext4, and the kernel's `fail_io_timeout` and `fail_make_request` (the latter never reaches the driver and only checks that the error is passed on).
- **Data integrity:** fio with 4 jobs at queue depth 32 writes, then verifies every block with CRC32C while commands are dropped and the controller is reset; interrupt and polled queues.
- **File system:** ext4 with a journal across a reload.
- **Bounce buffers:** a second boot with `swiotlb=force`.
- **Kernel checkers:** the same tests on a kernel with KASAN, lockdep, kmemleak and DMA API debugging, with a clean log (`env/build-kernel.sh blkdebug`, then `CONFIG=debug env/project test mynvme 10 --solution`). That kernel lacks `CONFIG_DEBUG_KOBJECT_RELEASE`: in Linux 6.18.71 it makes KASAN report a use-after-free for any removed disk (reproduced with the in-tree `zram`; see [step 6](docs/step06/README.md)).

## Measured

`projects/mynvme/bench.sh --solution` runs fio (4 KiB, `io_uring`, `O_DIRECT`) on this driver and on the in-tree `nvme` driver, built as modules beside it. **All numbers come from QEMU's software emulation (no KVM) and are only good for comparing with each other.** IOPS, medians of three 5-second rounds, 4-core host that was also doing other work, 2026-12-29:

![IOPS with interrupt queues, polled queues and a single queue](images/bench_en.svg)

| workload | QD x jobs | mynvme, 4 irq queues | mynvme, 2 polled | mynvme, 1 queue | nvme, irq | nvme, polled |
|---|---|---|---|---|---|---|
| randread | 1 x 1 | 842 | 1805 | 767 | 899 | 1560 |
| randread | 1 x 4 | 1446 | 2224 | 2034 | 1499 | 2166 |
| randread | 32 x 1 | 1292 | 2420 | 1229 | 1337 | 2323 |
| randread | 32 x 4 | 4207 | 8983 | 6716 | 5379 | 8240 |
| randwrite | 1 x 1 | 923 | 1472 | 725 | 899 | 1429 |
| randwrite | 1 x 4 | 1472 | 1972 | 2171 | 1413 | 1869 |
| randwrite | 32 x 1 | 1309 | 2306 | 1141 | 1266 | 2243 |
| randwrite | 32 x 4 | 4033 | 8902 | 6043 | 5951 | 9107 |

- **Polling:** at queue depth 1 the mean completion latency of random reads fell from 720 us to 238 us (writes 653 to 285) with no interrupts at all.
- **Against the in-tree driver:** of the 16 pairs, most have overlapping ranges over the three runs, and the medians differ in both directions. Two pairs do not overlap, one each way: interrupt-driven random reads at depth 32 with 4 jobs (4207 here, 5379 for `nvme`) and polled random reads at depth 1 (1805 against 1560). The causes were not looked into; this data does not show which driver is faster.
- **Four interrupt queues were not faster than one.** With 4 jobs the single queue had the higher median (random reads at depth 32: 6716 against 4207, ranges apart; random writes: 6043 against 4033, ranges overlapping). The cause was not isolated. Two differences are visible: at depth 32 with 4 jobs, one queue took about 10 interrupts per 100 I/Os against about 30, and a single hardware queue gets the `mq-deadline` scheduler by default.
- The spread between rounds was 20% (median) and up to 70%.

## Limitations

- Never run on real hardware. Behaviour was checked against the Linux driver and QEMU, not clause by clause against the NVMe specification.
- QEMU's Abort command does nothing, so the branch for a successful abort has not run.
- No reaction to `CSTS.CFS` until a command times out; the number of queues cannot change across a reset.
- After a function-level reset under the loaded driver (sysfs `reset`) the next command times out, the Abort goes to a disabled controller and times out too, and the driver gives up; it has to be reloaded.
- No shutdown notification, suspend/resume, PCI error recovery or reset handlers, hot plug or asynchronous events.
- One namespace (NSID 1), no metadata, no SGLs, no discard or write zeroes.
- Whether `.map_queues` is there cannot be seen by a test: with one set of vectors the default mapping is identical.
- Waiting for `CSTS.RDY` to drop after a disable cannot be tested: QEMU changes it immediately.

## CV entries

Every number below comes from this repository; re-run the commands and put in your own.

- Wrote a blk-mq PCI driver for NVMe on Linux 6.18 from scratch (about 1,800 lines of C): admin and I/O queues, PRPs, per-CPU MSI-X queue pairs, polled queues, tracepoints; ext4 runs on it.
- Implemented timeout recovery (abort, controller reset, requeue, giving up without leaving a request behind) and tested it with 20 fault-injection scenarios, including fio CRC32C verification with resets during I/O, on kernels with KASAN, lockdep and DMA API debugging.
- Added polled I/O queues: in QEMU software emulation, mean completion latency of 4 KiB random reads at queue depth 1 fell from 720 us to 238 us (medians of three 5 s runs, which varied widely; not a hardware figure).

To put in your own numbers: `env/project test mynvme 10` for the scenarios, `wc -l projects/mynvme/my/*.[ch]` for the size, `projects/mynvme/bench.sh` for the latencies.

## Interview questions

<details><summary>Why is there a phase bit in completion entries?</summary>

The CQ lives in host memory and there is no tail pointer to read. The controller inverts the phase each time it wraps, so the driver can tell a new entry from an old one without an MMIO read.
</details>

<details><summary>A command timed out. Why not just unmap the buffer and fail the request?</summary>

A timeout says nothing about the device: it may still write to the buffer later. First the command has to be known dead: aborted and completed, or the controller disabled (or its bus mastering cleared).
</details>

<details><summary>How do you make sure a request is completed exactly once during a reset?</summary>

Quiesce so that nothing is being queued, synchronize the timeout handler away, disable the controller, consume the CQ entries that had arrived, then walk the started requests and skip those already marked complete. CQ entries are only consumed under a lock.
</details>

<details><summary>What happens to I/O submitted during a reset?</summary>

The queues are quiesced, so the requests wait in the block layer and are dispatched after the unquiesce.
</details>

<details><summary>Where is a write barrier needed around the rings?</summary>

The submission entry must be visible before the doorbell write (`writel()` includes that barrier). On the completion side, `dma_rmb()` orders the phase check before the reads of the rest of the entry.
</details>

<details><summary>PRP versus SGL?</summary>

PRPs are a list of pages: only the first may start inside a page and only the last may end inside one, hence `virt_boundary_mask`. SGLs are address and length pairs without that rule, and optional in NVMe.
</details>

<details><summary>When does polling pay off?</summary>

When the device latency is comparable to the cost of an interrupt and a wakeup, queue depth is low and there is a CPU to burn. With more runnable threads than CPUs it hurts.
</details>

<details><summary>What do flush and FUA do?</summary>

With a volatile write cache a completed write may not be durable. Flush persists all previously completed writes; FUA makes one write durable before it completes. A journal commit uses both.
</details>

More, in Chinese, with extension tasks: [step 10](docs/step10/README.md).

## License and references

GPL-2.0 (see the SPDX line in each source file). The design was compared with the Linux driver in `drivers/nvme/host` (GPL-2.0); no code was copied from it. Register names and constants come from `include/linux/nvme.h`.
