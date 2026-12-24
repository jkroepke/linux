/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef _ASM_WASM_MMU_CONTEXT_H
#define _ASM_WASM_MMU_CONTEXT_H

#include <linux/mm_types.h>

/* Loads the page tables of @next into the CPU emulator (mm/tlb.c) */
void switch_mm(struct mm_struct *prev, struct mm_struct *next,
	       struct task_struct *tsk);

#define activate_mm(prev, next)	switch_mm((prev), (next), NULL)

#include <asm-generic/mm_hooks.h>
#include <asm-generic/mmu_context.h>

#endif
