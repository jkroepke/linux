# The WebAssembly kernel of the tabernetes pods

This branch is Linux compiled to WebAssembly, the kernel of the experimental
pod runtime of [tabernetes](https://github.com/jkroepke/tabernetes): the
kernel is a Wasm module, and an emulator runs only the `linux/arm64` programs
of the image. This fork exists to build the pod kernels; nothing here goes
upstream.

The design, the numbers and what was tried are in
[`vm/AGENTS.md`](https://github.com/jkroepke/tabernetes/blob/main/vm/AGENTS.md)
of tabernetes, with the CPU, the host side in JavaScript and the tests.

## Branches and releases

- `tabernetes/<series>-<arch>`, for example `tabernetes/7.3-wasm`: the stable
  releases of one series with our commits. `x86` is the i386 kernel that runs
  in [v86](https://github.com/jkroepke/v86), `wasm` this port. The series is a
  [longterm](https://www.kernel.org/category/releases.html) one, 7.3 until
  October 2028: any other gets fixes for some three months, and then our commits
  have to move to the next one. The first kernels of `wasm` were 7.4.
- `v<version>-tabernetes-<arch>.<n>`, for example `v7.3.11-tabernetes-wasm.1`:
  a released kernel. `n` counts the builds with our changes to one stable
  release. tabernetes pins such a release by its checksum.

**Never delete or move a tag.** It is the source of a kernel that
tabernetes has shipped, and the GPL asks for it.

Every push of a changed kernel makes a release
(`.github/workflows/tabernetes.yaml`). Nothing runs on a schedule:
`tabernetes/merge-stable.sh` merges the newest stable release of the series.

## Where our code is

| Path | What |
| --- | --- |
| `arch/wasm` | the port: tasks on stacks of the engine, page tables in our own format, the user ABI of arm64 with its vDSO |
| `arch/wasm/kernel/setup.c` | the start, `/proc/cpuinfo` with names for `lscpu`, and `/sys/class/dmi/id` with the ones of the computer. The "Model" of `lscpu` is the release of tabernetes, which the host gives as `wasm.release=` on the command line. `wasm.product="..."` is the name of the computer |
| `arch/wasm/configs/pod.config` | the options on top of `allnoconfig` |
| `arch/wasm/configs/node.config` | more of them, for a kernel that runs a kubelet with containerd (`join --here` of tabernetes): cgroups, overlayfs, bridge, VXLAN, netfilter with the queue that kube-network-policies needs |
| `kernel/configs.c` | `/proc/config.gz` without `.incbin`, which the assembler of LLVM has not for wasm |
| `arch/wasm/configs/smp.config` | several CPUs, for the kernel of a node: see "Several CPUs" |
| `arch/wasm/include/asm/a64_cpu.h` | the contract with the CPU emulator, the same file as in tabernetes |
| `fs/tabfs` | the file systems of a pod: images and volumes |
| `drivers/net/wasm_net.c`, `drivers/tty/hvc/hvc_wasm_pod.c` | the network and the control line of the pod |
| `drivers/crypto/wasm_gcm.c` | AES-GCM by Web Crypto, for the records of kernel TLS |
| `mm/mm_init.c` (`CONFIG_RAM_ON_DEMAND`) | RAM that costs nothing until a program needs it, with a limit that can change (`ram=`, `vm.ram_limit`) |

## Several CPUs

With `CONFIG_SMP`, each CPU is an instance of this module and of the CPU
emulator in a worker of the host, all in one shared memory (`wasm.cpus=` on the
command line, at most `NR_CPUS`, which is 8). The kernel image starts behind the
memory of all of their emulators, 16 MiB each (`WASM_KERNEL_BASE`). What is
different from other ports:

- **A task that sleeps in the kernel cannot move to another CPU.** Its frames
  are on a stack of the engine, and that belongs to the worker. A task moves
  only where nothing of it is on a stack: before it runs for the first time,
  between two slices of user code, and at the end of a system call
  (`wasm_task_movable()`, `go_to()`).
- **A task is given away late** (`wasm_spread()` in `kernel/sched/core.c`). It
  takes some 25 us to wake the worker of an idle CPU and 100 us until a program
  runs there, but 4 us to switch to it here. So a child starts on the CPU of
  its parent, and only what has waited behind user code for 0.5 ms goes to an
  idle CPU. Two processes that talk over a pipe took 47 us per round trip with
  the rules of upstream, now 5.6 us (one CPU: 4 to 5 us).
- **The tasks of a quiet machine gather on CPU 0** (`arch/wasm/kernel/quiet.c`),
  because to wake a worker costs the computer more than many a task does when it
  runs for a moment. While all CPUs together are busy for less than 40 % of one,
  a task goes there at the end of a system call. They spread again when the CPUs
  are busy for more than 60 %, or when tasks have waited for each other for 20 ms.
  An idle node of Kubernetes woke its CPUs 400 times per second, now 130 times,
  and the browser needs 12 % less CPU time for it (Apple M4).
- **The accessed and dirty bits are set by other CPUs at any time**, as by the
  hardware elsewhere: an entry of a page table changes only by atomic
  operations. A CPU that takes an entry away waits until no CPU is in the
  middle of a copy from or to user memory (`asm/uaccess.h`).
- **The per-CPU data and the kernel image are not in data segments**, which
  every instance would write again: tabernetes moves them into a custom section
  that the host writes once.
- **A CPU that waits for another one sleeps in between** (`smp_cond_load_relaxed()`
  in `asm/barrier.h`), because the other one may need the core of this one: a
  CPU here is a thread of a browser on a computer that does more than that. The
  emulator does the same. With two machines of 4 CPUs on 4 cores, 600 pipelines
  of a shell took 2.6 s before, and 1.4 s and half of the CPU time since. A
  test-and-set lock, as other guests of a hypervisor have it, brought nothing
  more.
- All calls of devices run in the worker of CPU 0, the others wait for them.

A computer with weak memory ordering (Arm) must have the atomic instructions of
Armv8.1 (LSE) for more than one CPU: only with them is an atomic operation that
returns a value a full barrier, as `Documentation/atomic_t.txt` asks. A compare
and exchange that fails is none in either case, so the barriers beside atomic
operations are real ones there (`asm/barrier.h`). wasm does not tell whether the
computer has LSE. Every Mac and every Arm computer with Windows 11 has it, a
Raspberry Pi 4 has not: tabernetes gives a node one CPU where it cannot know.

## Build it

```bash
docker build -f tabernetes/Dockerfile --output type=local,dest=out .
```

or with LLVM 20 and Binaryen 134 or newer on the host:

```bash
export WASM_OPT=<binaryen>/bin/wasm-opt
KCONFIG_ALLCONFIG=arch/wasm/configs/pod.config make ARCH=wasm LLVM=-20 LD=wasm-ld-20 allnoconfig
make ARCH=wasm LLVM=-20 LD=wasm-ld-20 -j"$(nproc)" vmlinux.wasm
```

The kernel of a node takes all three files:

```bash
cat arch/wasm/configs/{pod,node,smp}.config > /tmp/node.config
KCONFIG_ALLCONFIG=/tmp/node.config make O=/tmp/node ARCH=wasm LLVM=-20 LD=wasm-ld-20 allnoconfig
make O=/tmp/node ARCH=wasm LLVM=-20 LD=wasm-ld-20 -j"$(nproc)" vmlinux.wasm
```

With Docker, `--target pod` or `--target node` builds only one of the two kernels. CI does
that in two jobs side by side and gives each the files that `ccache` kept of the
last build (`--build-context ccache=<directory>`, see the `Dockerfile`).

To try it in a checkout of tabernetes, copy `vmlinux.wasm` to
`vm/dist/`, the one of a node to `vm/dist/node/`.
