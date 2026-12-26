// SPDX-License-Identifier: GPL-2.0-only
/*
 * The CPU emulator as the MMU: it walks the page tables of the address
 * space that it was given, and it caches translations per ASID and decoded
 * code per physical page.
 */

#include <linux/mm.h>
#include <linux/sched.h>
#include <linux/pagemap.h>
#include <asm/tlbflush.h>
#include <asm/tlb.h>
#include <asm/cacheflush.h>
#include <asm/mmu_context.h>
#include <asm/cpu.h>

/*
 * ASIDs. An address space gets one when it runs user code for the first
 * time, and keeps it for its life. When all 65535 are used, the emulator
 * drops all translations and a new generation starts with ASID 1: every
 * address space then gets a new one when it runs next.
 *
 * Another CPU may run user code meanwhile, and it goes on under its old ASID.
 * So an address space that is loaded there keeps the number, and no other one
 * gets it in the new generation.
 */
#define ASID_BITS	16
#define ASID_MASK	((1UL << ASID_BITS) - 1)

static unsigned long asid_generation = 1UL << ASID_BITS;
static unsigned long asid_next = 1;
#ifdef CONFIG_SMP
static DEFINE_SPINLOCK(asid_lock);	/* loaded_id of all CPUs, too */
static unsigned long asid_kept[NR_CPUS];

static void keep_asids(void)
{
	int cpu;

	for_each_online_cpu(cpu)
		asid_kept[cpu] = cpu == smp_processor_id() ? 0 :
				 wasm_pcpus[cpu].loaded_id & ASID_MASK;
}

static bool asid_is_kept(unsigned long asid)
{
	int cpu;

	for_each_online_cpu(cpu)
		if (asid_kept[cpu] == asid)
			return true;
	return false;
}

/* The id of the new generation for @old if a CPU has that one loaded, else 0 */
static unsigned long kept_id(unsigned long old)
{
	unsigned long id = 0;
	int cpu;

	for_each_online_cpu(cpu) {
		if (old && wasm_pcpus[cpu].loaded_id == old) {
			id = asid_generation | (old & ASID_MASK);
			WRITE_ONCE(wasm_pcpus[cpu].loaded_id, id);
		}
	}
	return id;
}

/* No CPU uses an entry any more that was taken away (asm/uaccess.h) */
static void wait_uaccess(void)
{
	int cpu;

	for_each_online_cpu(cpu)
		if (cpu != smp_processor_id())
			while (__atomic_load_n(&wasm_pcpus[cpu].uaccess, __ATOMIC_SEQ_CST))
				;
}
#define loaded_mm	(wasm_pcpu()->loaded_mm)
#define loaded_id	(wasm_pcpu()->loaded_id)
#else
static struct mm_struct *loaded_mm;
static unsigned long loaded_id;
static inline void keep_asids(void) { }
static inline bool asid_is_kept(unsigned long asid) { return false; }
static inline unsigned long kept_id(unsigned long old) { return 0; }
static inline void wait_uaccess(void) { }
#endif

static unsigned long new_id(unsigned long old)
{
	unsigned long id = kept_id(old);

	if (id)
		return id;
	do {
		if (asid_next > ASID_MASK) {
			a64_flush_all();
			asid_generation += 1UL << ASID_BITS;
			asid_next = 1;
			keep_asids();
		}
	} while (asid_is_kept(asid_next++));
	return asid_generation | (asid_next - 1);
}

/* The address space of the user code that runs next */
void wasm_mm_load(struct mm_struct *mm)
{
	unsigned long id = READ_ONCE(mm->context.id);

	if (likely(mm == loaded_mm && id == READ_ONCE(loaded_id)))
		return;
#ifdef CONFIG_SMP
	spin_lock(&asid_lock);
	id = mm->context.id;
#endif
	if (unlikely((id ^ asid_generation) >> ASID_BITS)) {
		id = new_id(id);
		WRITE_ONCE(mm->context.id, id);
	}
	loaded_mm = mm;
	WRITE_ONCE(loaded_id, id);
#ifdef CONFIG_SMP
	spin_unlock(&asid_lock);
#endif
	a64_set_space(__pa(mm->pgd), id & ASID_MASK);
}

/* The CPU emulator is new: it has no address space and no translations */
void wasm_tlb_forget(void)
{
	loaded_mm = NULL;
}

/*
 * The ASID of @mm if the emulator can have translations of it. One of an old
 * generation counts: another CPU may have it loaded.
 */
static inline bool mm_asid(struct mm_struct *mm, u32 *asid)
{
	smp_mb();	/* a CPU that gives it an ASID now sees the new entries */
	*asid = READ_ONCE(mm->context.id) & ASID_MASK;
	return *asid;
}

void flush_tlb_all(void)
{
	a64_flush_all();
	wait_uaccess();
}

void flush_tlb_mm(struct mm_struct *mm)
{
	u32 asid;

	if (mm_asid(mm, &asid))
		a64_flush_asid(asid);
	wait_uaccess();
}

void wasm_flush_range(struct mm_struct *mm, unsigned long start, unsigned long end)
{
	u32 asid;

	if (mm_asid(mm, &asid))
		a64_flush_range(asid, start, end);
	wait_uaccess();
}

void flush_tlb_page(struct vm_area_struct *vma, unsigned long addr)
{
	wasm_flush_range(vma->vm_mm, addr, addr + PAGE_SIZE);
}

void flush_tlb_range(struct vm_area_struct *vma, unsigned long start,
		     unsigned long end)
{
	wasm_flush_range(vma->vm_mm, start, end);
}

/* The kernel wrote code to physical memory */
void wasm_code_range(unsigned long phys, unsigned long len)
{
	a64_code_changed(phys, phys + len);
}

/*
 * A page gets an executable mapping (set_ptes()). If its contents may have
 * changed since the emulator saw it last, what the emulator has decoded of
 * it is dropped. A page that was freed and allocated again has lost
 * PG_arch_1, and flush_dcache_folio() clears it.
 */
void wasm_sync_icache(pte_t pte, unsigned int nr)
{
	struct folio *folio = page_folio(pte_page(pte));

	if (!test_bit(PG_dcache_clean, &folio->flags.f)) {
		wasm_code_range(folio_pfn(folio) << PAGE_SHIFT, folio_size(folio));
		set_bit(PG_dcache_clean, &folio->flags.f);
	}
}
