# The kernel of the pods of tabernetes that run in v86: Linux for i386,
# cross-compiled with clang on any build platform. From the root of this tree:
#
#   docker build -f tabernetes/Dockerfile --output type=local,dest=out .
#
# writes to out/kernel what a pod VM needs (vmlinux and the licenses) and to
# out/debug what the profiler of jkroepke/v86 needs (System.map, config).
ARG KERNEL_IMAGE=mirror.gcr.io/library/ubuntu:26.04

FROM --platform=$BUILDPLATFORM ${KERNEL_IMAGE} AS build
ARG DEBIAN_FRONTEND=noninteractive
RUN apt-get update \
  && apt-get install -y --no-install-recommends bc bison clang flex libelf-dev libssl-dev lld llvm lz4 make patch perl python3 \
  && rm -rf /var/lib/apt/lists/*
WORKDIR /src
COPY . /src
ENV ARCH=i386 LLVM=1
RUN set -eux; \
    make -s tinyconfig; \
    ./scripts/kconfig/merge_config.sh -m .config tabernetes/x86.config >/dev/null; \
    make -s olddefconfig; \
    for o in X86_32 M686 SERIAL_8250_CONSOLE VIRTIO_PCI VIRTIO_NET NET_9P_VIRTIO 9P_FS DEVTMPFS BLK_DEV_INITRD COMPAT_32BIT_TIME HIGHMEM4G KERNEL_LZ4 NO_HZ_IDLE X86_LOCAL_APIC LTO_CLANG_FULL TRANSPARENT_HUGEPAGE; do \
      grep -q "^CONFIG_$o=y" .config || { echo "x86.config: CONFIG_$o did not make it into .config" >&2; exit 1; }; \
    done; \
    # SLUB_TINY must be off; the loop above checks only options that are on.
    ! grep -q "^CONFIG_SLUB_TINY=y" .config || { echo "x86.config: CONFIG_SLUB_TINY is still on" >&2; exit 1; }; \
    # The hot kernel functions of pods first, those that call each other on
    # the same page (kernel-order.md).
    order=/src/tabernetes/kernel-order.txt; \
    make -s -j"$(nproc)" vmlinux KERNEL_ORDER="$order"; \
    first="$(head -n 1 "$order")"; \
    addr="$(awk -v s="$first" '$3 == s { print $1; exit }' System.map)"; \
    stext="$(awk '$3 == "_stext" { print $1 }' System.map)"; \
    [ -n "$addr" ] && [ $((0x$addr - 0x$stext)) -lt 65536 ] \
      || { echo "kernel-order.txt: $first is not at the start of .text" >&2; exit 1; }; \
    # A stale order (renamed functions after a kernel upgrade) only makes
    # pods slower; below 90 % of the names, make a new one (kernel-order.md).
    found="$(awk 'NR == FNR { want[$1] = 1; n++; next } ($3 in want) && !seen[$3]++ { m++ } END { printf "%d %d", m, n }' "$order" System.map)"; \
    echo "kernel-order.txt: ${found% *} of ${found#* } functions found"; \
    [ $(( ${found% *} * 100 )) -ge $(( ${found#* } * 90 )) ] \
      || { echo "kernel-order.txt is stale for this kernel, see tabernetes/kernel-order.md" >&2; exit 1; }; \
    # The kernel unpacked: a bzImage unpacks itself on the emulated CPU,
    # which took longer than the BIOS.
    mkdir -p /out/kernel/licenses /out/debug; \
    llvm-objcopy --strip-all vmlinux /out/kernel/vmlinux; \
    # Linux is GPL-2.0 with the syscall note: its license goes with it.
    cat COPYING LICENSES/preferred/GPL-2.0 LICENSES/exceptions/Linux-syscall-note > /out/kernel/licenses/linux.txt; \
    make -s kernelversion > /out/kernel/licenses/linux-version.txt; \
    cp System.map /out/debug/System.map; \
    cp .config /out/debug/config

FROM scratch
COPY --from=build /out/ /
