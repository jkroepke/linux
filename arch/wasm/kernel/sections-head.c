// SPDX-License-Identifier: GPL-2.0-only
/* The first object of the link: see sections.h */

#define S(sec, start, stop) \
	char start[0] __attribute__((section(#sec), used, aligned(1)));
#include "sections.h"

/*
 * The bounds of the read-only data (is_kernel_rodata(), kfree_const()):
 * wasm-ld puts the segments .rodata* before all others, each name for itself.
 */
char __start_rodata[0] __attribute__((section(".rodata..wasm_start"), used, aligned(1)));

#ifdef CONFIG_SMP
char __per_cpu_start[0] __attribute__((section(".data..percpu"), used, aligned(4096)));
char __per_cpu_load[0] __attribute__((section(".data..percpu"), used, aligned(4096)));
#endif
