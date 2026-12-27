# The kernel of the pods of tabernetes that is WebAssembly itself: arch/wasm,
# built as wasm64 and lowered to a 32-bit memory. From the root of this tree:
#
#   docker build -f tabernetes/Dockerfile --output type=local,dest=out .
#
# writes to out/kernel what a pod needs (vmlinux.wasm and the licenses), the
# larger kernel of a Kubernetes node in the browser (node/vmlinux.wasm), which
# runs on up to eight CPUs, and to out/debug the configurations.
ARG KERNEL_IMAGE=mirror.gcr.io/library/ubuntu:26.04

FROM --platform=$BUILDPLATFORM ${KERNEL_IMAGE} AS build
ARG DEBIAN_FRONTEND=noninteractive
# LLVM 20 is what arch/wasm is tested with. nodejs runs wasm-opt.
RUN apt-get update \
  && apt-get install -y --no-install-recommends bc bison clang-20 flex gcc libc6-dev lld-20 llvm-20 make nodejs perl python3 \
  && rm -rf /var/lib/apt/lists/*
# wasm-opt of Binaryen, 134 or newer: the lowering of the 64-bit memory of older
# releases is wrong for tail calls and tables
ADD --checksum=sha256:2b6d8f751d06b3631dc3ee7ffc91d5d76c13eb6352fb3743e98858036cb9705e https://registry.npmjs.org/binaryen/-/binaryen-134.0.0.tgz /binaryen.tgz
RUN mkdir /opt/binaryen && tar -xzf /binaryen.tgz -C /opt/binaryen
WORKDIR /src
COPY . /src
# who built it, in "Linux version" of dmesg and /proc/version; uname -r has the
# CONFIG_LOCALVERSION of pod.config and nothing of git (LOCALVERSION is set)
ENV KBUILD_BUILD_USER=jkroepke KBUILD_BUILD_HOST=tabernetes LOCALVERSION=
ENV ARCH=wasm LLVM=-20 LD=wasm-ld-20 WASM_OPT=/opt/binaryen/package/bin/wasm-opt
RUN set -eux; \
    mkdir -p /out/kernel/licenses /out/kernel/node /out/debug; \
    # build <directory> <configuration>...: the options are on top of allnoconfig
    build() { \
      dir="/build/$1"; shift; \
      mkdir -p "$dir"; \
      (cd arch/wasm/configs && cat "$@") > "$dir.config"; \
      KCONFIG_ALLCONFIG="$dir.config" make -s O="$dir" allnoconfig LD="$LD"; \
      for o in $(sed -n 's/^CONFIG_\([A-Z0-9_]*\)=y$/\1/p' "$dir.config"); do \
        grep -q "^CONFIG_$o=y" "$dir/.config" || { echo "$*: CONFIG_$o did not make it into .config" >&2; exit 1; }; \
      done; \
      make -s O="$dir" -j"$(nproc)" vmlinux.wasm LD="$LD"; \
    }; \
    build pod pod.config; \
    cp /build/pod/vmlinux.wasm /out/kernel/vmlinux.wasm; \
    cp /build/pod/.config /out/debug/config; \
    # what uname -r says, for kubectl get nodes
    cp /build/pod/include/config/kernel.release /out/kernel/licenses/linux-release.txt; \
    build node pod.config node.config smp.config; \
    cp /build/node/vmlinux.wasm /out/kernel/node/vmlinux.wasm; \
    cp /build/node/.config /out/debug/config-node; \
    # Linux is GPL-2.0 with the syscall note: its license goes with it.
    cat COPYING LICENSES/preferred/GPL-2.0 LICENSES/exceptions/Linux-syscall-note > /out/kernel/licenses/linux.txt; \
    make -s kernelversion > /out/kernel/licenses/linux-version.txt; \
    rm -rf /build
# the engine of Node.js (V8, as in Chrome) takes it, and what the host calls is there
RUN node -e ' \
    const smp = ["wasm_cpu0", "wasm_secondary", "wasm_host_calls"]; \
    for (const [file, more] of [["vmlinux.wasm", []], ["node/vmlinux.wasm", smp]]) { \
    const m = new WebAssembly.Module(require("fs").readFileSync("/out/kernel/" + file)); \
    const have = new Set(WebAssembly.Module.exports(m).map((e) => e.name)); \
    const missing = ["wasm_boot_params", "wasm_boot", "wasm_resume", "wasm_task_entry", "wasm_irq_pending", ...more].filter((n) => !have.has(n)); \
    if (missing.length) throw new Error(file + " does not export " + missing); \
    const memory = WebAssembly.Module.imports(m).find((i) => i.kind === "memory"); \
    if (memory?.module !== "env") throw new Error(file + " does not import env.memory"); \
    }'

FROM scratch
COPY --from=build /out/ /
