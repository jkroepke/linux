# The kernel of the pods of tabernetes that is WebAssembly itself: arch/wasm,
# built as wasm64 and lowered to a 32-bit memory. From the root of this tree:
#
#   docker build -f tabernetes/Dockerfile --output type=local,dest=out .
#
# writes to out/kernel what a pod needs (vmlinux.wasm and the licenses), the
# larger kernel of a Kubernetes node in the browser (node/vmlinux.wasm), which
# runs on up to eight CPUs, and to out/debug the configurations.
#
# BuildKit builds both at the same time. "--target pod" and "--target node" make
# one of them, as CI does in two jobs: "out" is its part of the files above and
# "ccache" what ccache kept. "--build-context ccache=<directory>" gives that to
# the next build, which then compiles only what is new.
ARG KERNEL_IMAGE=mirror.gcr.io/library/ubuntu:26.04

# empty, unless --build-context puts a directory in its place
FROM scratch AS ccache

FROM --platform=$BUILDPLATFORM ${KERNEL_IMAGE} AS tools
ARG DEBIAN_FRONTEND=noninteractive
# LLVM 20 is what arch/wasm is tested with. nodejs runs wasm-opt.
RUN apt-get update \
  && apt-get install -y --no-install-recommends bc bison ccache clang-20 flex gcc libc6-dev lld-20 llvm-20 make nodejs perl python3 \
  && rm -rf /var/lib/apt/lists/*
# wasm-opt of Binaryen, 134 or newer: the lowering of the 64-bit memory of older
# releases is wrong for tail calls and tables
ADD --checksum=sha256:2b6d8f751d06b3631dc3ee7ffc91d5d76c13eb6352fb3743e98858036cb9705e https://registry.npmjs.org/binaryen/-/binaryen-134.0.0.tgz /binaryen.tgz
RUN mkdir /opt/binaryen && tar -xzf /binaryen.tgz -C /opt/binaryen
# who built it, in "Linux version" of dmesg and /proc/version; uname -r has the
# CONFIG_LOCALVERSION of pod.config and nothing of git (LOCALVERSION is set)
ENV KBUILD_BUILD_USER=jkroepke KBUILD_BUILD_HOST=tabernetes LOCALVERSION=
ENV ARCH=wasm LLVM=-20 LD=wasm-ld-20 WASM_OPT=/opt/binaryen/package/bin/wasm-opt
ENV CCACHE_DIR=/ccache
# build-kernel <directory> <configuration>...: the options are on top of allnoconfig
COPY --chmod=755 <<'EOF' /usr/local/bin/build-kernel
#!/bin/sh
set -eux
dir="/build/$1"; shift
mkdir -p "$dir"
(cd arch/wasm/configs && cat "$@") > "$dir.config"
KCONFIG_ALLCONFIG="$dir.config" make -s O="$dir" allnoconfig LD="$LD"
for o in $(sed -n 's/^CONFIG_\([A-Z0-9_]*\)=y$/\1/p' "$dir.config"); do
  grep -q "^CONFIG_$o=y" "$dir/.config" || { echo "$*: CONFIG_$o did not make it into .config" >&2; exit 1; }
done
# The package names the compiler: by default ccache looks at the time and size of
# the small clang binary, and the compiler is in the library beside it.
CCACHE_COMPILERCHECK="string:$(dpkg-query -W -f '${Package} ${Version} ' clang-20 'libllvm20*' 'libclang-cpp20*')"
export CCACHE_COMPILERCHECK
ccache --zero-stats
make -s O="$dir" -j"$(nproc)" vmlinux.wasm LD="$LD" CC="ccache clang-20"
ccache --show-stats
# only what this build used, or the cache grows with each commit
ccache --evict-older-than 3600s
EOF
# check-kernel <file> <export>...: the engine of Node.js (V8, as in Chrome) takes
# it, and what the host calls is there
COPY <<'EOF' /usr/local/lib/check-kernel.cjs
const [file, ...more] = process.argv.slice(2);
const m = new WebAssembly.Module(require("fs").readFileSync(file));
const have = new Set(WebAssembly.Module.exports(m).map((e) => e.name));
const missing = ["wasm_boot_params", "wasm_boot", "wasm_resume", "wasm_task_entry", "wasm_irq_pending", ...more].filter((n) => !have.has(n));
if (missing.length) throw new Error(file + " does not export " + missing);
const memory = WebAssembly.Module.imports(m).find((i) => i.kind === "memory");
if (memory?.module !== "env") throw new Error(file + " does not import env.memory");
EOF
WORKDIR /src

FROM tools AS build-pod
COPY --from=ccache / /ccache/
RUN --mount=type=bind,target=/src set -eux; \
    build-kernel pod pod.config; \
    mkdir -p /out/kernel/licenses /out/debug; \
    cp /build/pod/vmlinux.wasm /out/kernel/vmlinux.wasm; \
    cp /build/pod/.config /out/debug/config; \
    # what uname -r says, for kubectl get nodes
    cp /build/pod/include/config/kernel.release /out/kernel/licenses/linux-release.txt; \
    # Linux is GPL-2.0 with the syscall note: its license goes with it.
    cat COPYING LICENSES/preferred/GPL-2.0 LICENSES/exceptions/Linux-syscall-note > /out/kernel/licenses/linux.txt; \
    make -s kernelversion > /out/kernel/licenses/linux-version.txt; \
    rm -rf /build; \
    node /usr/local/lib/check-kernel.cjs /out/kernel/vmlinux.wasm

FROM tools AS build-node
COPY --from=ccache / /ccache/
RUN --mount=type=bind,target=/src set -eux; \
    build-kernel node pod.config node.config smp.config; \
    mkdir -p /out/kernel/node /out/debug; \
    cp /build/node/vmlinux.wasm /out/kernel/node/vmlinux.wasm; \
    cp /build/node/.config /out/debug/config-node; \
    rm -rf /build; \
    node /usr/local/lib/check-kernel.cjs /out/kernel/node/vmlinux.wasm wasm_cpu0 wasm_secondary wasm_host_calls

FROM scratch AS pod
COPY --from=build-pod /out/ /out/
COPY --from=build-pod /ccache/ /ccache/

FROM scratch AS node
COPY --from=build-node /out/ /out/
COPY --from=build-node /ccache/ /ccache/

FROM scratch
COPY --from=build-pod /out/ /
COPY --from=build-node /out/ /
