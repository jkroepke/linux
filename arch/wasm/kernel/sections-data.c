// SPDX-License-Identifier: GPL-2.0-only
/*
 * Symbols of the linker script of other architectures that mean nothing
 * here: the code of a wasm module is not in its memory, and a pointer to a
 * function is an index of the table.
 */

#include <linux/kconfig.h>
#include <asm/thread_info.h>

#define NOWHERE(sym) char sym[0] __attribute__((used))

NOWHERE(_text);
NOWHERE(_stext);
NOWHERE(_etext);
NOWHERE(_sinittext);
NOWHERE(_einittext);
NOWHERE(__init_begin);
NOWHERE(__init_end);
NOWHERE(__sched_text_start);
NOWHERE(__sched_text_end);
NOWHERE(__cpuidle_text_start);
NOWHERE(__cpuidle_text_end);
NOWHERE(__lock_text_start);
NOWHERE(__lock_text_end);
NOWHERE(__entry_text_start);
NOWHERE(__entry_text_end);
NOWHERE(__irqentry_text_start);
NOWHERE(__irqentry_text_end);
NOWHERE(__softirqentry_text_start);
NOWHERE(__softirqentry_text_end);
NOWHERE(__noinstr_text_start);
NOWHERE(__noinstr_text_end);
NOWHERE(__kprobes_text_start);
NOWHERE(__kprobes_text_end);
NOWHERE(__start_rodata);
NOWHERE(__end_rodata);
NOWHERE(_sdata);
NOWHERE(_edata);
NOWHERE(__bss_start);
NOWHERE(__bss_stop);
NOWHERE(_end);
#ifndef CONFIG_SMP
NOWHERE(__per_cpu_start);
NOWHERE(__per_cpu_end);
#endif
NOWHERE(__start_init_stack);
NOWHERE(__end_init_stack);

/* The host loads the initramfs (wasm_boot_params) */
NOWHERE(__initramfs_start);
unsigned long __initramfs_size;

unsigned long init_stack[THREAD_SIZE / sizeof(unsigned long)]
	__attribute__((aligned(THREAD_SIZE)));
