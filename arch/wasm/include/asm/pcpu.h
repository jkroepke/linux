/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef _ASM_WASM_PCPU_H
#define _ASM_WASM_PCPU_H

/*
 * What a CPU knows of itself. Each CPU is an instance of the kernel in a
 * thread of the host, all in one shared memory; a global of the instance
 * points to its record. A task keeps its CPU while it has a stack of the
 * engine, so the pointer never changes within a function.
 */
#ifndef __ASSEMBLER__
struct task_struct;
struct mm_struct;
struct a64_info;

struct wasm_pcpu {
	struct task_struct *current_task;
	unsigned long offset;		/* of the per-CPU data */
	unsigned long irq_enabled;
	unsigned long irq_count;
	unsigned int *pending;		/* interrupts, see wasm_irq_pending */
	unsigned int cpu;
	unsigned int uaccess;		/* it uses the page tables now */
	struct task_struct *last_task;
	unsigned long long deadline;
	struct a64_info *info;
	struct mm_struct *loaded_mm;
	unsigned long loaded_id;
	unsigned long long last_yield;
	unsigned int fence;		/* see __smp_mb() */
	unsigned long cond_count;	/* see wasm_cond_resched() */
} __attribute__((aligned(128)));

extern struct wasm_pcpu wasm_pcpus[];

static __always_inline struct wasm_pcpu *wasm_pcpu(void)
{
	struct wasm_pcpu *p;

	asm(".globaltype wasm_this_cpu, i64\n\tglobal.get wasm_this_cpu\n\tlocal.set %0" : "=r" (p));
	return p;
}

/* bits of wasm_irq_pending beside those of devices */
#define WASM_IPI_CALL		28
#define WASM_IPI_RESCHED	29
#define WASM_IPI_MASK		(3U << WASM_IPI_CALL)
#endif
#endif
