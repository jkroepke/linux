// SPDX-License-Identifier: GPL-2.0-only
/*
 * Access to user memory. The kernel is not in the address space of the
 * process, so it walks the page tables of current->mm itself, as the CPU
 * emulator does for user code, and it sets the accessed and dirty bits like
 * a CPU. Where the entry does not allow the access, the fault is handled as
 * for user code and the walk starts again.
 */

#include <linux/memblock.h>
#include <linux/mm.h>
#include <linux/sched.h>
#include <linux/uaccess.h>
#include <linux/export.h>
#include <asm/traps.h>
#include <asm/pgtable.h>

/*
 * The kernel address of the user address @addr, good up to the end of its
 * page, or NULL.
 */
static void *user_page(unsigned long addr, bool write)
{
	const unsigned long need = _PAGE_PRESENT | (write ? _PAGE_WRITE : 0);
	const unsigned long set = _PAGE_ACCESSED | (write ? _PAGE_DIRTY : 0);
	struct mm_struct *mm = current->mm;
	int si_code;

	if (unlikely(!mm || addr >= TASK_SIZE))
		return NULL;

	for (;;) {
		unsigned long e, *table;
		int shift;
again:
		table = (unsigned long *)mm->pgd;

		for (shift = PGDIR_SHIFT; ; shift -= 9) {
			unsigned long *ep = table + ((addr >> shift) & 511);

			e = *ep;
			if (shift == PAGE_SHIFT) {
				if (unlikely((e & need) != need))
					break;
				if (unlikely((e & set) != set) &&
				    unlikely(cmpxchg(ep, e, e | set) != e))
					goto again;	/* another CPU changed it */
				return __va((e & _PAGE_ADDR) | (addr & ~PAGE_MASK));
			}
			if (unlikely(!(e & _PAGE_PRESENT)))
				break;
			table = __va(e & _PAGE_ADDR);
		}
		if (pagefault_disabled())
			return NULL;
		wasm_uaccess_end();
		if (wasm_fault(addr, write ? A64_WRITE : A64_READ, NULL, &si_code)) {
			wasm_uaccess_begin();
			return NULL;
		}
		wasm_uaccess_begin();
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
		void *p = (wasm_uaccess_begin(), user_page(addr, false));

		if (unlikely(!p)) {
			wasm_uaccess_end();
			break;
		}
		memcpy(to, p, chunk);
		wasm_uaccess_end();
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
		void *p = (wasm_uaccess_begin(), user_page(addr, true));

		if (unlikely(!p)) {
			wasm_uaccess_end();
			break;
		}
		memcpy(p, from, chunk);
		wasm_uaccess_end();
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
		void *p = (wasm_uaccess_begin(), user_page(addr, true));

		if (unlikely(!p)) {
			wasm_uaccess_end();
			break;
		}
		memset(p, 0, chunk);
		wasm_uaccess_end();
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
		const char *p = (wasm_uaccess_begin(), user_page(addr, false));
		unsigned long len;

		if (unlikely(!p)) {
			wasm_uaccess_end();
			return -EFAULT;
		}
		len = strnlen(p, chunk);
		memcpy(dst + done, p, len);
		wasm_uaccess_end();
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
		const char *p = (wasm_uaccess_begin(), user_page(addr, false));
		unsigned long len;

		if (unlikely(!p)) {
			wasm_uaccess_end();
			return 0;
		}
		len = strnlen(p, chunk);
		wasm_uaccess_end();
		done += len;
		if (len < chunk)
			return done + 1;
		addr += chunk;
	}
	return n + 1;
}
EXPORT_SYMBOL(strnlen_user);

/* An access outside of the memory ends the kernel, there is no fault to handle */
bool copy_from_kernel_nofault_allowed(const void *unsafe_src, size_t size)
{
	unsigned long from = (unsigned long)unsafe_src;
	unsigned long end = (unsigned long)max_low_pfn << PAGE_SHIFT;

	return from >= PAGE_SIZE && size <= end && from <= end - size;
}
