/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef _ASM_WASM_TLBFLUSH_H
#define _ASM_WASM_TLBFLUSH_H

#include <linux/mm_types.h>

/*
 * The TLB is the cache of translations of the CPU emulator, by ASID
 * (mm/tlb.c). It needs a flush only when an entry is taken away or gets
 * fewer rights; the kernel itself walks the page tables for every access.
 */
void flush_tlb_all(void);
void flush_tlb_mm(struct mm_struct *mm);
void flush_tlb_page(struct vm_area_struct *vma, unsigned long addr);
void flush_tlb_range(struct vm_area_struct *vma, unsigned long start,
		     unsigned long end);

static inline void flush_tlb_kernel_range(unsigned long start, unsigned long end)
{
}

#endif
