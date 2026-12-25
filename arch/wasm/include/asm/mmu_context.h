/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef _ASM_WASM_MMU_CONTEXT_H
#define _ASM_WASM_MMU_CONTEXT_H

#include <linux/mm_types.h>

/*
 * The CPU emulator caches translations per ASID, so a switch of the address
 * space flushes nothing: switch_mm() only notes which one is next, and
 * wasm_mm_load() gives it to the emulator before user code runs (mm/tlb.c).
 */
static inline void switch_mm(struct mm_struct *prev, struct mm_struct *next,
			     struct task_struct *tsk)
{
}

#define activate_mm(prev, next)	do { } while (0)

static inline int init_new_context(struct task_struct *tsk, struct mm_struct *mm)
{
	mm->context.id = 0;
	return 0;
}
#define init_new_context init_new_context

void wasm_mm_load(struct mm_struct *mm);
void wasm_mm_ids(struct mm_struct *mm, u32 *pgd, u32 *asid);
void wasm_tlb_forget(void);

#include <asm-generic/mm_hooks.h>
#include <asm-generic/mmu_context.h>

#endif
