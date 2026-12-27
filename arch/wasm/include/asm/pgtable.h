/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef _ASM_WASM_PGTABLE_H
#define _ASM_WASM_PGTABLE_H

/*
 * User page tables: four levels of 512 entries of 8 bytes, 4 KiB pages,
 * 48-bit addresses, in the format of the CPU emulator (asm/a64_cpu.h). It
 * walks them and sets the accessed and dirty bits itself. The kernel has
 * no page tables: swapper_pg_dir is empty and never loaded.
 */

#include <asm-generic/pgtable-nop4d.h>
#include <asm/a64_cpu.h>

#define PMD_SHIFT	21
#define PMD_SIZE	(1UL << PMD_SHIFT)
#define PMD_MASK	(~(PMD_SIZE - 1))
#define PUD_SHIFT	30
#define PUD_SIZE	(1UL << PUD_SHIFT)
#define PUD_MASK	(~(PUD_SIZE - 1))
#define PGDIR_SHIFT	39
#define PGDIR_SIZE	(1UL << PGDIR_SHIFT)
#define PGDIR_MASK	(~(PGDIR_SIZE - 1))

#define PTRS_PER_PGD	512
#define PTRS_PER_PUD	512
#define PTRS_PER_PMD	512
#define PTRS_PER_PTE	512
#define USER_PTRS_PER_PGD	PTRS_PER_PGD

#define _PAGE_PRESENT	A64_PTE_PRESENT
#define _PAGE_WRITE	A64_PTE_WRITE
#define _PAGE_EXEC	A64_PTE_EXEC
#define _PAGE_ACCESSED	A64_PTE_ACCESSED
#define _PAGE_DIRTY	A64_PTE_DIRTY
/* The bits of the kernel. PROT_NONE: only in an entry that is not present */
#define _PAGE_PROTNONE	(1UL << 6)
#define _PAGE_SPECIAL	(1UL << 7)
/* in a swap entry */
#define _PAGE_SWP_EXCLUSIVE	(1UL << 7)

#define _PAGE_ADDR	A64_PTE_ADDR
#define _PAGE_TABLE	_PAGE_PRESENT
#define _PAGE_CHG_MASK	(_PAGE_ADDR | _PAGE_ACCESSED | _PAGE_DIRTY | _PAGE_SPECIAL)

#define PAGE_NONE	__pgprot(_PAGE_PROTNONE | _PAGE_ACCESSED)
#define PAGE_READONLY	__pgprot(_PAGE_PRESENT | _PAGE_ACCESSED)
#define PAGE_READEXEC	__pgprot(_PAGE_PRESENT | _PAGE_ACCESSED | _PAGE_EXEC)
#define PAGE_SHARED	__pgprot(_PAGE_PRESENT | _PAGE_ACCESSED | _PAGE_WRITE)
#define PAGE_SHAREDEXEC	__pgprot(_PAGE_PRESENT | _PAGE_ACCESSED | _PAGE_WRITE | _PAGE_EXEC)
#define PAGE_KERNEL	__pgprot(_PAGE_PRESENT | _PAGE_WRITE | _PAGE_ACCESSED | _PAGE_DIRTY)
#define PAGE_KERNEL_RO	__pgprot(_PAGE_PRESENT | _PAGE_ACCESSED | _PAGE_DIRTY)
#define PAGE_KERNEL_EXEC	PAGE_KERNEL

#ifndef __ASSEMBLER__

#include <linux/mm_types.h>

extern pgd_t swapper_pg_dir[PTRS_PER_PGD];

/* The kernel has no virtual memory of its own (mm/vmalloc-flat.c) */
#define VMALLOC_START	0UL
#define VMALLOC_END	0UL

#define pte_ERROR(e) \
	pr_err("%s:%d: bad pte %016lx.\n", __FILE__, __LINE__, pte_val(e))
#define pmd_ERROR(e) \
	pr_err("%s:%d: bad pmd %016lx.\n", __FILE__, __LINE__, pmd_val(e))
#define pud_ERROR(e) \
	pr_err("%s:%d: bad pud %016lx.\n", __FILE__, __LINE__, pud_val(e))
#define pgd_ERROR(e) \
	pr_err("%s:%d: bad pgd %016lx.\n", __FILE__, __LINE__, pgd_val(e))

#define set_pte(ptep, pteval)	(*(ptep) = (pteval))
#define set_pmd(pmdp, pmdval)	(*(pmdp) = (pmdval))
#define set_pud(pudp, pudval)	(*(pudp) = (pudval))
#define set_p4d(p4dp, p4dval)	(*(p4dp) = (p4dval))

#define pte_none(x)	(!pte_val(x))
#define pte_present(x)	(pte_val(x) & (_PAGE_PRESENT | _PAGE_PROTNONE))
#define pte_clear(mm, addr, ptep)	set_pte(ptep, __pte(0))

/* An entry of an upper level: PRESENT and the address of the next table */
#define pmd_none(x)	(!pmd_val(x))
#define pmd_present(x)	(pmd_val(x) & _PAGE_PRESENT)
#define pmd_bad(x)	((pmd_val(x) & ~_PAGE_ADDR) != _PAGE_TABLE)
#define pmd_clear(pmdp)	set_pmd(pmdp, __pmd(0))
#define pmd_pfn(pmd)	((pmd_val(pmd) & _PAGE_ADDR) >> PAGE_SHIFT)
#define pmd_page(pmd)	pfn_to_page(pmd_pfn(pmd))

static inline unsigned long pmd_page_vaddr(pmd_t pmd)
{
	return (unsigned long)__va(pmd_val(pmd) & _PAGE_ADDR);
}

#define pud_none(x)	(!pud_val(x))
#define pud_present(x)	(pud_val(x) & _PAGE_PRESENT)
#define pud_bad(x)	((pud_val(x) & ~_PAGE_ADDR) != _PAGE_TABLE)
#define pud_clear(pudp)	set_pud(pudp, __pud(0))
#define pud_pfn(pud)	((pud_val(pud) & _PAGE_ADDR) >> PAGE_SHIFT)
#define pud_page(pud)	pfn_to_page(pud_pfn(pud))

static inline pmd_t *pud_pgtable(pud_t pud)
{
	return (pmd_t *)__va(pud_val(pud) & _PAGE_ADDR);
}

#define p4d_none(x)	(!p4d_val(x))
#define p4d_present(x)	(p4d_val(x) & _PAGE_PRESENT)
#define p4d_bad(x)	((p4d_val(x) & ~_PAGE_ADDR) != _PAGE_TABLE)
#define p4d_clear(p4dp)	set_p4d(p4dp, __p4d(0))
#define p4d_pfn(p4d)	((p4d_val(p4d) & _PAGE_ADDR) >> PAGE_SHIFT)
#define p4d_page(p4d)	pfn_to_page(p4d_pfn(p4d))

static inline pud_t *p4d_pgtable(p4d_t p4d)
{
	return (pud_t *)__va(p4d_val(p4d) & _PAGE_ADDR);
}

static inline int pte_write(pte_t pte)	{ return !!(pte_val(pte) & _PAGE_WRITE); }
static inline int pte_dirty(pte_t pte)	{ return !!(pte_val(pte) & _PAGE_DIRTY); }
static inline int pte_young(pte_t pte)	{ return !!(pte_val(pte) & _PAGE_ACCESSED); }
static inline int pte_special(pte_t pte) { return !!(pte_val(pte) & _PAGE_SPECIAL); }
static inline int pte_exec(pte_t pte)	{ return !!(pte_val(pte) & _PAGE_EXEC); }

static inline pte_t pte_wrprotect(pte_t pte)	{ pte_val(pte) &= ~_PAGE_WRITE; return pte; }
static inline pte_t pte_mkclean(pte_t pte)	{ pte_val(pte) &= ~_PAGE_DIRTY; return pte; }
static inline pte_t pte_mkold(pte_t pte)	{ pte_val(pte) &= ~_PAGE_ACCESSED; return pte; }
static inline pte_t pte_mkwrite_novma(pte_t pte) { pte_val(pte) |= _PAGE_WRITE; return pte; }
static inline pte_t pte_mkdirty(pte_t pte)	{ pte_val(pte) |= _PAGE_DIRTY; return pte; }
static inline pte_t pte_mkyoung(pte_t pte)	{ pte_val(pte) |= _PAGE_ACCESSED; return pte; }
static inline pte_t pte_mkspecial(pte_t pte)	{ pte_val(pte) |= _PAGE_SPECIAL; return pte; }

#define PFN_PTE_SHIFT		PAGE_SHIFT
#define pte_pfn(x)		((pte_val(x) & _PAGE_ADDR) >> PAGE_SHIFT)
#define pfn_pte(pfn, prot)	__pte(((unsigned long)(pfn) << PAGE_SHIFT) | pgprot_val(prot))
#define pte_page(x)		pfn_to_page(pte_pfn(x))

static inline pte_t pte_modify(pte_t pte, pgprot_t newprot)
{
	return __pte((pte_val(pte) & _PAGE_CHG_MASK) | pgprot_val(newprot));
}

/*
 * The CPU emulator caches decoded and compiled code by physical page. As
 * on arm64, a page whose contents may have changed (PG_arch_1 is not set)
 * is made clean when it gets an executable mapping (mm/tlb.c).
 */
void wasm_sync_icache(pte_t pte, unsigned int nr);

static inline void set_ptes(struct mm_struct *mm, unsigned long addr,
			    pte_t *ptep, pte_t pte, unsigned int nr)
{
	if ((pte_val(pte) & (_PAGE_PRESENT | _PAGE_EXEC | _PAGE_SPECIAL)) ==
	    (_PAGE_PRESENT | _PAGE_EXEC))
		wasm_sync_icache(pte, nr);
	for (;;) {
		set_pte(ptep, pte);
		if (--nr == 0)
			break;
		ptep++;
		pte_val(pte) += PAGE_SIZE;
	}
}
#define set_ptes set_ptes

struct vm_area_struct;
struct vm_fault;

/* A new or less strict entry needs no flush: the emulator caches no misses */
static inline void update_mmu_cache_range(struct vm_fault *vmf,
		struct vm_area_struct *vma, unsigned long address,
		pte_t *ptep, unsigned int nr)
{
}
#define update_mmu_cache(vma, addr, ptep) \
	update_mmu_cache_range(NULL, vma, addr, ptep, 1)

#define flush_tlb_fix_spurious_fault(vma, address, ptep)	do { } while (0)

/*
 * Swap entries: neither _PAGE_PRESENT (bit 0) nor _PAGE_PROTNONE (bit 6) is
 * set. The exclusive marker is bit 7, the type in bits 8 to 12, the offset
 * from bit 13.
 */
#define __swp_type(x)		(((x).val >> 8) & 0x1f)
#define __swp_offset(x)		((x).val >> 13)
#define __swp_entry(type, offset) \
	((swp_entry_t) { (((unsigned long)(type) & 0x1f) << 8) | ((unsigned long)(offset) << 13) })
#define __pte_to_swp_entry(pte)	((swp_entry_t) { pte_val(pte) })
#define __swp_entry_to_pte(x)	((pte_t) { (x).val })

static inline bool pte_swp_exclusive(pte_t pte)
{
	return pte_val(pte) & _PAGE_SWP_EXCLUSIVE;
}

static inline pte_t pte_swp_mkexclusive(pte_t pte)
{
	pte_val(pte) |= _PAGE_SWP_EXCLUSIVE;
	return pte;
}

static inline pte_t pte_swp_clear_exclusive(pte_t pte)
{
	pte_val(pte) &= ~_PAGE_SWP_EXCLUSIVE;
	return pte;
}

#ifdef CONFIG_SMP
/* another CPU may set the accessed and dirty bits at any time */
#define __HAVE_ARCH_PTEP_GET_AND_CLEAR
static inline pte_t ptep_get_and_clear(struct mm_struct *mm, unsigned long addr,
				       pte_t *ptep)
{
	return __pte(__atomic_exchange_n(&pte_val(*ptep), 0, __ATOMIC_SEQ_CST));
}

#define __HAVE_ARCH_PTEP_SET_WRPROTECT
static inline void ptep_set_wrprotect(struct mm_struct *mm, unsigned long addr,
				      pte_t *ptep)
{
	__atomic_fetch_and(&pte_val(*ptep), ~_PAGE_WRITE, __ATOMIC_SEQ_CST);
}

#define __HAVE_ARCH_PTEP_TEST_AND_CLEAR_YOUNG
static inline bool ptep_test_and_clear_young(struct vm_area_struct *vma,
					     unsigned long addr, pte_t *ptep)
{
	return __atomic_fetch_and(&pte_val(*ptep), ~_PAGE_ACCESSED,
				  __ATOMIC_SEQ_CST) & _PAGE_ACCESSED;
}

#define __HAVE_ARCH_PTEP_SET_ACCESS_FLAGS
static inline int ptep_set_access_flags(struct vm_area_struct *vma,
					unsigned long addr, pte_t *ptep,
					pte_t entry, int dirty)
{
	unsigned long old = pte_val(*ptep);

	if (old == pte_val(entry))
		return 0;
	while (!__atomic_compare_exchange_n(&pte_val(*ptep), &old,
					    pte_val(entry) | (old & (_PAGE_ACCESSED | _PAGE_DIRTY)),
					    false, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST))
		;
	flush_tlb_fix_spurious_fault(vma, addr, ptep);
	return 1;
}
#endif

void paging_init(void);

#endif /* !__ASSEMBLER__ */
#endif
