/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef _ASM_WASM_FUTEX_H
#define _ASM_WASM_FUTEX_H

#include <linux/futex.h>
#include <linux/uaccess.h>
#include <asm/errno.h>

/*
 * One CPU and nothing preempts the kernel: an operation on the word is
 * atomic once the kernel has the address of the word for a write.
 */
static inline int arch_futex_atomic_op_inuser(int op, u32 oparg, int *oval,
					      u32 __user *uaddr)
{
	u32 *p, oldval, newval;

	if (!access_ok(uaddr, sizeof(u32)) || ((unsigned long)uaddr & 3))
		return -EFAULT;
	wasm_uaccess_begin();
	p = wasm_user_ptr((unsigned long)uaddr, true);
	if (!p) {
		wasm_uaccess_end();
		return -EFAULT;
	}
again:
	oldval = READ_ONCE(*p);

	switch (op) {
	case FUTEX_OP_SET:
		newval = oparg;
		break;
	case FUTEX_OP_ADD:
		newval = oldval + oparg;
		break;
	case FUTEX_OP_OR:
		newval = oldval | oparg;
		break;
	case FUTEX_OP_ANDN:
		newval = oldval & ~oparg;
		break;
	case FUTEX_OP_XOR:
		newval = oldval ^ oparg;
		break;
	default:
		wasm_uaccess_end();
		return -ENOSYS;
	}
	if ((IS_ENABLED(CONFIG_WASM_USER_CPUS) || IS_ENABLED(CONFIG_SMP))) {
		if (__sync_val_compare_and_swap(p, oldval, newval) != oldval)
			goto again;
	} else {
		*p = newval;
	}
	wasm_uaccess_end();
	*oval = oldval;
	return 0;
}

static inline int futex_atomic_cmpxchg_inatomic(u32 *uval, u32 __user *uaddr,
						u32 oldval, u32 newval)
{
	u32 *p;

	if (!access_ok(uaddr, sizeof(u32)) || ((unsigned long)uaddr & 3))
		return -EFAULT;
	wasm_uaccess_begin();
	p = wasm_user_ptr((unsigned long)uaddr, true);
	if (!p) {
		wasm_uaccess_end();
		return -EFAULT;
	}
	if ((IS_ENABLED(CONFIG_WASM_USER_CPUS) || IS_ENABLED(CONFIG_SMP))) {
		*uval = __sync_val_compare_and_swap(p, oldval, newval);
		wasm_uaccess_end();
		return 0;
	}
	*uval = *p;
	if (*p == oldval)
		*p = newval;
	wasm_uaccess_end();
	return 0;
}

#endif
