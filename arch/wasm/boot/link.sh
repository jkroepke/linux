#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
#
# Links vmlinux.wasm with stock wasm-ld: no linker script, no modpost and no
# kallsyms. sections-head.o must be the first object and sections-tail.o the
# last one (arch/wasm/kernel/sections.h). vmlinux.a is linked whole and in
# its order, which is the order of the initcalls of a level.
#
# The kernel is wasm64 code. wasm-opt of Binaryen (WASM_OPT, version 134 or
# newer) then makes the memory and the table 32-bit: pointers stay i64 in
# the code and are wrapped where they are used as an address. An engine
# checks the bounds of every access to a 64-bit memory, and not every
# browser has one. It also takes out the functions that nothing refers to:
# wasm-ld could only do that together with sections such as the initcalls,
# which nothing refers to either (--no-gc-sections). The code of the other
# functions stays as it is.

set -e

LD="${LD:-wasm-ld}"
WASM_OPT="${WASM_OPT:-wasm-opt}"
base=$(sed -n 's/^CONFIG_WASM_KERNEL_BASE=//p' include/config/auto.conf)

snapshot=
if grep -q '^CONFIG_WASM_SNAPSHOT=y' include/config/auto.conf; then
	snapshot=--export=wasm_resume
fi

if grep -q "^CONFIG_SMP=y" include/config/auto.conf; then
	snapshot="${snapshot} --export=wasm_secondary --export=wasm_cpu0 --export=wasm_host_calls"
fi

libs=
for lib in ${KBUILD_VMLINUX_LIBS}; do
	libs="${libs} ${lib}"
done

# the version with the build number and the date; init/version.c only has a
# weak one without them
${MAKE:-make} -f "${srctree:-.}/scripts/Makefile.build" obj=init init/version-timestamp.o

${LD} -o vmlinux.wasm64 -mwasm64 \
	--no-entry --no-gc-sections --no-merge-data-segments \
	--import-memory --global-base=$((base)) -z stack-size=4096 \
	--export=wasm_boot --export=wasm_boot_params --export=wasm_task_entry \
	--export=wasm_irq_pending ${snapshot} \
	--export=__heap_base --export-table \
	-Map=vmlinux.wasm.map --error-limit=0 \
	arch/wasm/kernel/sections-head.o \
	--whole-archive vmlinux.a --no-whole-archive \
	init/version-timestamp.o ${libs} \
	arch/wasm/kernel/sections-tail.o

${WASM_OPT} --memory64-lowering --table64-lowering \
	--remove-unused-module-elements ${WASM_OPT_FLAGS} \
	--enable-memory64 --enable-bulk-memory --enable-mutable-globals \
	--enable-threads --enable-sign-ext --enable-nontrapping-float-to-int \
	-g -o vmlinux.wasm vmlinux.wasm64
