#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
#
# Links vmlinux.wasm with stock wasm-ld: no linker script, no modpost and no
# kallsyms. sections-head.o must be the first object and sections-tail.o the
# last one (arch/wasm/kernel/sections.h). vmlinux.a is linked whole and in
# its order, which is the order of the initcalls of a level.

set -e

LD="${LD:-wasm-ld}"
base=$(sed -n 's/^CONFIG_WASM_KERNEL_BASE=//p' include/config/auto.conf)

libs=
for lib in ${KBUILD_VMLINUX_LIBS}; do
	libs="${libs} ${lib}"
done

${LD} -o vmlinux.wasm \
	--no-entry --no-gc-sections --no-merge-data-segments \
	--import-memory --global-base=$((base)) -z stack-size=4096 \
	--export=wasm_boot --export=wasm_boot_params --export=wasm_task_entry \
	--export=wasm_irq_pending --export=wasm_jit_pending \
	--export=__heap_base --export-table \
	-Map=vmlinux.wasm.map --error-limit=0 \
	arch/wasm/kernel/sections-head.o \
	--whole-archive vmlinux.a --no-whole-archive \
	${libs} \
	arch/wasm/kernel/sections-tail.o
