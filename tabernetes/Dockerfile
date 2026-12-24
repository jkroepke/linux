# The kernel of the pods of tabernetes that is WebAssembly itself: arch/wasm,
# built as wasm64 and lowered to a 32-bit memory. From the root of this tree:
#
#   docker build -f tabernetes/Dockerfile --output type=local,dest=out .
#
# writes to out/kernel what a pod needs (vmlinux.wasm and the licenses) and to
# out/debug the configuration.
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
ENV ARCH=wasm LLVM=-20 LD=wasm-ld-20 WASM_OPT=/opt/binaryen/package/bin/wasm-opt
RUN set -eux; \
    KCONFIG_ALLCONFIG=arch/wasm/configs/pod.config make -s allnoconfig LD="$LD"; \
    for o in $(sed -n 's/^CONFIG_\([A-Z0-9_]*\)=y$/\1/p' arch/wasm/configs/pod.config); do \
      grep -q "^CONFIG_$o=y" .config || { echo "pod.config: CONFIG_$o did not make it into .config" >&2; exit 1; }; \
    done; \
    make -s -j"$(nproc)" vmlinux.wasm LD="$LD"; \
    mkdir -p /out/kernel/licenses /out/debug; \
    cp vmlinux.wasm /out/kernel/vmlinux.wasm; \
    # Linux is GPL-2.0 with the syscall note: its license goes with it.
    cat COPYING LICENSES/preferred/GPL-2.0 LICENSES/exceptions/Linux-syscall-note > /out/kernel/licenses/linux.txt; \
    make -s kernelversion > /out/kernel/licenses/linux-version.txt; \
    cp .config /out/debug/config
# the engine of Node.js (V8, as in Chrome) takes it, and what the host calls is there
RUN node -e ' \
    const m = new WebAssembly.Module(require("fs").readFileSync("/out/kernel/vmlinux.wasm")); \
    const have = new Set(WebAssembly.Module.exports(m).map((e) => e.name)); \
    const missing = ["wasm_boot_params", "wasm_boot", "wasm_resume", "wasm_task_entry", "wasm_irq_pending"].filter((n) => !have.has(n)); \
    if (missing.length) throw new Error("vmlinux.wasm does not export " + missing); \
    const memory = WebAssembly.Module.imports(m).find((i) => i.kind === "memory"); \
    if (memory?.module !== "env") throw new Error("vmlinux.wasm does not import env.memory");'

FROM scratch
COPY --from=build /out/ /
