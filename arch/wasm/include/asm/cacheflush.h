/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef _ASM_WASM_CACHEFLUSH_H
#define _ASM_WASM_CACHEFLUSH_H

#include <linux/mm_types.h>

/*
 * The only cache is the decoded and compiled code of the CPU emulator, by
 * physical page. The rules are those of arm64: a page is clean once it was
 * mapped executable (PG_arch_1, wasm_sync_icache() in mm/tlb.c), whatever
 * changes its contents in the kernel marks it dirty again, and user code
 * that writes code says so itself (IC IVAU, which the emulator handles).
 */
#define PG_dcache_clean		PG_arch_1

void wasm_code_range(unsigned long phys, unsigned long len);

#define ARCH_IMPLEMENTS_FLUSH_DCACHE_PAGE 1
static inline void flush_dcache_folio(struct folio *folio)
{
	if (test_bit(PG_dcache_clean, &folio->flags.f))
		clear_bit(PG_dcache_clean, &folio->flags.f);
}
#define flush_dcache_folio flush_dcache_folio

static inline void flush_dcache_page(struct page *page)
{
	flush_dcache_folio(page_folio(page));
}

/* ptrace wrote to a page of the tracee: a breakpoint */
#define flush_icache_user_page(vma, page, addr, len) \
	wasm_code_range(page_to_pfn(page) << PAGE_SHIFT, PAGE_SIZE)

#include <asm-generic/cacheflush.h>

#endif
