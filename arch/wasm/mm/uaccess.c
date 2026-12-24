// SPDX-License-Identifier: GPL-2.0-only
/*
 * Access to user memory. The kernel is not in the address space of the
 * process, so it walks the page tables of current->mm itself, as the CPU
 * emulator does for user code, and it sets the accessed and dirty bits like
 * a CPU. Where the entry does not allow the access, the fault is handled as
 * for user code and the walk starts again.
 */

#include <linux/mm.h>
#include <linux/sched.h>
#include <linux/uaccess.h>
#include <linux/export.h>
#include <asm/cacheflush.h>
#include <asm/fault.h>
#include <asm/pgtable.h>

/*
 * The kernel address of the user address @addr, good up to the end of its
 * page, or NULL.
 */
static void *user_page(unsigned long addr, bool write)
{
	const unsigned long need = _PAGE_PRESENT | _PAGE_USER |
				   (write ? _PAGE_RW : 0);
	const unsigned long set = _PAGE_ACCESSED | (write ? _PAGE_DIRTY : 0);
	struct mm_struct *mm = current->mm;
	int si_code;

	if (unlikely(!mm || addr >= TASK_SIZE))
		return NULL;

	for (;;) {
		unsigned long pde = pgd_val(mm->pgd[addr >> PGDIR_SHIFT]);

		if (likely(pde & _PAGE_PRESENT)) {
			pte_t *ptep = (pte_t *)__va(pde & PAGE_MASK) +
				      ((addr >> PAGE_SHIFT) & (PTRS_PER_PTE - 1));
			unsigned long pte = pte_val(*ptep);

			if (likely((pte & need) == need)) {
				if (unlikely((pte & set) != set))
					set_pte(ptep, __pte(pte | set));
				if (write)
					wasm_code_range(pte & PAGE_MASK, PAGE_SIZE);
				return __va((pte & PAGE_MASK) | (addr & ~PAGE_MASK));
			}
		}
		if (pagefault_disabled())
			return NULL;
		if (wasm_fault(addr, write, NULL, &si_code))
			return NULL;
	}
}

void *wasm_user_ptr(unsigned long addr, bool write)
{
	return user_page(addr, write);
}
EXPORT_SYMBOL(wasm_user_ptr);

unsigned long raw_copy_from_user(void *to, const void __user *from,
				 unsigned long n)
{
	unsigned long addr = (unsigned long)from;

	while (n) {
		unsigned long chunk = min(n, PAGE_SIZE - (addr & ~PAGE_MASK));
		void *p = user_page(addr, false);

		if (unlikely(!p))
			break;
		memcpy(to, p, chunk);
		to += chunk;
		addr += chunk;
		n -= chunk;
	}
	return n;
}
EXPORT_SYMBOL(raw_copy_from_user);

unsigned long raw_copy_to_user(void __user *to, const void *from,
			       unsigned long n)
{
	unsigned long addr = (unsigned long)to;

	while (n) {
		unsigned long chunk = min(n, PAGE_SIZE - (addr & ~PAGE_MASK));
		void *p = user_page(addr, true);

		if (unlikely(!p))
			break;
		memcpy(p, from, chunk);
		from += chunk;
		addr += chunk;
		n -= chunk;
	}
	return n;
}
EXPORT_SYMBOL(raw_copy_to_user);

unsigned long __clear_user(void __user *to, unsigned long n)
{
	unsigned long addr = (unsigned long)to;

	while (n) {
		unsigned long chunk = min(n, PAGE_SIZE - (addr & ~PAGE_MASK));
		void *p = user_page(addr, true);

		if (unlikely(!p))
			break;
		memset(p, 0, chunk);
		addr += chunk;
		n -= chunk;
	}
	return n;
}
EXPORT_SYMBOL(__clear_user);

long strncpy_from_user(char *dst, const char __user *src, long count)
{
	unsigned long addr = (unsigned long)src;
	long done = 0;

	if (unlikely(count <= 0))
		return 0;
	while (done < count) {
		unsigned long chunk = min_t(unsigned long, count - done,
					    PAGE_SIZE - (addr & ~PAGE_MASK));
		const char *p = user_page(addr, false);
		unsigned long len;

		if (unlikely(!p))
			return -EFAULT;
		len = strnlen(p, chunk);
		memcpy(dst + done, p, len);
		done += len;
		if (len < chunk) {
			dst[done] = 0;
			return done;
		}
		addr += chunk;
	}
	return done;
}
EXPORT_SYMBOL(strncpy_from_user);

/* The length with the NUL, more than @n if there is none, 0 for a fault */
long strnlen_user(const char __user *src, long n)
{
	unsigned long addr = (unsigned long)src;
	long done = 0;

	if (unlikely(n <= 0))
		return 0;
	while (done < n) {
		unsigned long chunk = min_t(unsigned long, n - done,
					    PAGE_SIZE - (addr & ~PAGE_MASK));
		const char *p = user_page(addr, false);
		unsigned long len;

		if (unlikely(!p))
			return 0;
		len = strnlen(p, chunk);
		done += len;
		if (len < chunk)
			return done + 1;
		addr += chunk;
	}
	return n + 1;
}
EXPORT_SYMBOL(strnlen_user);
