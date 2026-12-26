# The WebAssembly kernel of the tabernetes pods

This branch is Linux compiled to WebAssembly, the kernel of the experimental
pod runtime of [tabernetes](https://github.com/jkroepke/tabernetes): the
kernel is a Wasm module, and an emulator runs only the `linux/arm64` programs
of the image. This fork exists to build the pod kernels; nothing here goes
upstream.

The design, the numbers and what was tried are in
[`wasmkernel/README.md`](https://github.com/jkroepke/tabernetes/blob/main/wasmkernel/README.md)
of tabernetes, with the CPU, the host side in JavaScript and the tests.

## Branches and releases

- `tabernetes/<series>-<arch>`, for example `tabernetes/7.4-wasm`: the stable
  releases of one series with our commits. `x86` is the i386 kernel that runs
  in [v86](https://github.com/jkroepke/v86), `wasm` this port.
- `v<version>-tabernetes-<arch>.<n>`, for example `v7.4.0-tabernetes-wasm.1`:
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
| `arch/wasm/configs/pod.config` | the options on top of `allnoconfig` |
| `arch/wasm/configs/node.config` | more of them, for a kernel that runs a kubelet with containerd (`join --here` of tabernetes): cgroups, overlayfs, bridge, VXLAN, netfilter |
| `arch/wasm/include/asm/a64_cpu.h` | the contract with the CPU emulator, the same file as in tabernetes |
| `fs/tabfs` | the file systems of a pod: images and volumes |
| `drivers/net/wasm_net.c`, `drivers/tty/hvc/hvc_wasm_pod.c` | the network and the control line of the pod |
| `mm/mm_init.c` (`CONFIG_RAM_ON_DEMAND`) | RAM that costs nothing until a program needs it, with a limit that can change (`ram=`, `vm.ram_limit`) |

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

The kernel of a node takes both files:

```bash
cat arch/wasm/configs/pod.config arch/wasm/configs/node.config > /tmp/node.config
KCONFIG_ALLCONFIG=/tmp/node.config make O=/tmp/node ARCH=wasm LLVM=-20 LD=wasm-ld-20 allnoconfig
make O=/tmp/node ARCH=wasm LLVM=-20 LD=wasm-ld-20 -j"$(nproc)" vmlinux.wasm
```

To try it in a checkout of tabernetes, copy `vmlinux.wasm` to
`wasmkernel/dist/`, the one of a node to `wasmkernel/dist/node/`.
