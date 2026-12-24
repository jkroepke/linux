/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef _ASM_WASM_TLB_H
#define _ASM_WASM_TLB_H

struct mmu_gather;
static inline void tlb_flush(struct mmu_gather *tlb);
#define tlb_flush tlb_flush

#include <asm-generic/tlb.h>
#include <asm/tlbflush.h>

void wasm_flush_range(struct mm_struct *mm, unsigned long start, unsigned long end);

static inline void tlb_flush(struct mmu_gather *tlb)
{
	/*
	 * An address space that goes away needs no flush: its ASID is not
	 * given to another one before all of the cache is dropped.
	 */
	if (tlb->fullmm)
		return;
	wasm_flush_range(tlb->mm, tlb->start, tlb->end);
}

#endif
