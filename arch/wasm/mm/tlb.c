// SPDX-License-Identifier: GPL-2.0-only
/*
 * The CPU emulator as the MMU: it walks the page tables of the address space
 * that switch_mm() gave it, and it has a TLB and a cache of compiled code.
 */

#include <linux/mm.h>
#include <linux/sched.h>
#include <linux/pagemap.h>
#include <asm/tlbflush.h>
#include <asm/cacheflush.h>
#include <asm/mmu_context.h>
#include <asm/v86.h>

static pgd_t *loaded_pgd;

void switch_mm(struct mm_struct *prev, struct mm_struct *next,
	       struct task_struct *tsk)
{
	if (loaded_pgd != next->pgd) {
		loaded_pgd = next->pgd;
		/* drops the whole TLB */
		v86_user_set_cr3(__pa(next->pgd));
	}
}

void flush_tlb_all(void)
{
	v86_user_flush_tlb();
}

void flush_tlb_mm(struct mm_struct *mm)
{
	if (mm->pgd == loaded_pgd)
		v86_user_flush_tlb();
}

void flush_tlb_page(struct vm_area_struct *vma, unsigned long addr)
{
	if (vma->vm_mm->pgd == loaded_pgd)
		v86_user_invlpg(addr);
}

void flush_tlb_range(struct vm_area_struct *vma, unsigned long start,
		     unsigned long end)
{
	if (vma->vm_mm->pgd != loaded_pgd)
		return;
	if (end - start > 32 * PAGE_SIZE) {
		v86_user_flush_tlb();
		return;
	}
	for (; start < end; start += PAGE_SIZE)
		v86_user_invlpg(start);
}

/*
 * The emulator compiles the code of a physical page and notices when user
 * code writes to that page. It does not see what the kernel writes, so the
 * kernel says it: when it writes to user memory (mm/uaccess.c), when it
 * changes a page of the page cache (flush_dcache_folio()), and when a page
 * is freed, which covers every page that gets new contents before it is
 * mapped again.
 */
void wasm_code_range(unsigned long phys, unsigned long len)
{
	v86_jit_dirty_cache(phys, phys + len);
}

void wasm_code_folio(struct folio *folio)
{
	wasm_code_range(folio_pfn(folio) << PAGE_SHIFT, folio_size(folio));
}

void arch_free_page(struct page *page, int order)
{
	wasm_code_range(page_to_pfn(page) << PAGE_SHIFT, PAGE_SIZE << order);
}
