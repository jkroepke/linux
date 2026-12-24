/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef _ASM_WASM_CACHEFLUSH_H
#define _ASM_WASM_CACHEFLUSH_H

#include <linux/mm_types.h>

/*
 * The only cache is the compiled code of the CPU emulator, per physical page.
 * It sees the writes of user code. The kernel tells it when it writes to a
 * page that user space may run: wasm_code_page() (mm/tlb.c).
 */
void wasm_code_range(unsigned long phys, unsigned long len);
void wasm_code_folio(struct folio *folio);

#define ARCH_IMPLEMENTS_FLUSH_DCACHE_PAGE 1
static inline void flush_dcache_folio(struct folio *folio)
{
	wasm_code_folio(folio);
}
#define flush_dcache_folio flush_dcache_folio

static inline void flush_dcache_page(struct page *page)
{
	flush_dcache_folio(page_folio(page));
}

#define flush_icache_user_page(vma, page, addr, len) \
	wasm_code_range(page_to_pfn(page) << PAGE_SHIFT, PAGE_SIZE)

#include <asm-generic/cacheflush.h>

#endif
