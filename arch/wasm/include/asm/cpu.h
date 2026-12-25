/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef _ASM_WASM_CPU_H
#define _ASM_WASM_CPU_H

/*
 * The CPU of user mode: an emulator of AArch64 at EL0 in a module of its
 * own, in the same linear memory. asm/a64_cpu.h is the contract with it (a
 * copy of wasmkernel/cpu/include/a64_cpu.h of tabernetes). Its functions
 * are imports. A pointer is an i32 there, although the kernel is built as
 * wasm64: the memory has 32-bit addresses once the module is lowered.
 */

#include <linux/types.h>
#include <asm/a64_cpu.h>

#define WASM_CPU(name) \
	__attribute__((import_module("cpu"), import_name(#name)))

WASM_CPU(a64_init) int a64_init(void);
WASM_CPU(a64_info) u32 a64_info(void);
WASM_CPU(a64_run) int a64_run(u32 regs, u32 budget, u32 flags);
WASM_CPU(a64_set_space) void a64_set_space(u32 pgd, u32 asid);
WASM_CPU(a64_flush_all) void a64_flush_all(void);
WASM_CPU(a64_flush_asid) void a64_flush_asid(u32 asid);
WASM_CPU(a64_flush_range) void a64_flush_range(u32 asid, u64 start, u64 end);
WASM_CPU(a64_code_changed) void a64_code_changed(u32 start, u32 end);

WASM_CPU(a64_sync) void a64_sync(void);

#ifdef CONFIG_SMP
#include <asm/pcpu.h>
#define wasm_cpu_info	(wasm_pcpu()->info)
#else
extern struct a64_info *wasm_cpu_info;
#endif

#endif
