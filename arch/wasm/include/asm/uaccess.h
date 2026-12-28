/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef _ASM_WASM_UACCESS_H
#define _ASM_WASM_UACCESS_H

/*
 * User memory is not in the address space of the kernel. Every access walks
 * the page tables of current->mm in software and faults the page in if the
 * entry does not allow the access (mm/uaccess.c).
 */

#include <linux/string.h>
#include <asm/processor.h>

#define __access_ok(addr, size) \
	((unsigned long)(addr) <= TASK_SIZE_MAX && (unsigned long)(size) <= TASK_SIZE_MAX - (unsigned long)(addr))

unsigned long raw_copy_from_user(void *to, const void __user *from, unsigned long n);
unsigned long raw_copy_to_user(void __user *to, const void *from, unsigned long n);
unsigned long __clear_user(void __user *to, unsigned long n);
#define __clear_user __clear_user
long strncpy_from_user(char *dst, const char __user *src, long count);
long strnlen_user(const char __user *src, long n);

/*
 * The kernel address of one aligned object of user memory that is within a
 * page, or NULL: for get_user() and put_user()
 */
void *wasm_user_ptr(unsigned long addr, bool write);


/*
 * A CPU that takes away an entry of a page table waits until no other CPU is
 * between these two (mm/tlb.c): the page behind the pointer stays until then.
 */
#ifdef CONFIG_SMP
#include <asm/pcpu.h>
static __always_inline void wasm_uaccess_begin(void)
{
	/* not a store: on an Arm host the walk could overtake it */
	__atomic_exchange_n(&wasm_pcpu()->uaccess, 1, __ATOMIC_SEQ_CST);
}
static __always_inline void wasm_uaccess_end(void)
{
	__atomic_store_n(&wasm_pcpu()->uaccess, 0, __ATOMIC_SEQ_CST);
}
#else
static inline void wasm_uaccess_begin(void) { }
static inline void wasm_uaccess_end(void) { }
#endif

#define __get_user_fn(sz, u, k)	wasm_get_user_fn(sz, u, k)
#define __put_user_fn(sz, u, k)	wasm_put_user_fn(sz, u, k)

static inline int wasm_get_user_fn(size_t size, const void __user *from, void *to)
{
	unsigned long addr = (unsigned long)from;

	if (likely((addr & (size - 1)) == 0)) {
		void *p;

		wasm_uaccess_begin();
		p = wasm_user_ptr(addr, false);
		if (unlikely(!p)) {
			wasm_uaccess_end();
			return -EFAULT;
		}
		switch (size) {
		case 1: *(u8 *)to = *(u8 *)p; wasm_uaccess_end(); return 0;
		case 2: *(u16 *)to = *(u16 *)p; wasm_uaccess_end(); return 0;
		case 4: *(u32 *)to = *(u32 *)p; wasm_uaccess_end(); return 0;
		case 8: *(u64 *)to = *(u64 *)p; wasm_uaccess_end(); return 0;
		}
		wasm_uaccess_end();
	}
	return raw_copy_from_user(to, from, size) ? -EFAULT : 0;
}

static inline int wasm_put_user_fn(size_t size, void __user *to, void *from)
{
	return raw_copy_to_user(to, from, size) ? -EFAULT : 0;
}

/*
 * Kernel memory is the linear memory: an access to it does not fault (out
 * of its bounds, the engine ends the kernel). Without these, the generic
 * code would take the kernel address for one of user space. The goto is for
 * the compiler only: without it, the label of the caller is unused.
 */
#define HAVE_GET_KERNEL_NOFAULT
#define __get_kernel_nofault(dst, src, type, err_label)		\
do {								\
	*(type *)(dst) = *(const type *)(src);			\
	if (0)							\
		goto err_label;					\
} while (0)
#define __put_kernel_nofault(dst, src, type, err_label)		\
	__get_kernel_nofault(dst, src, type, err_label)

#include <asm-generic/uaccess.h>

#endif
