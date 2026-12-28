/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef _ASM_WASM_SPINLOCK_H
#define _ASM_WASM_SPINLOCK_H
/*
 * The ticket lock of asm-generic. Only its unlock is our own: it wakes the CPUs
 * that sleep in the row (wasm_spin_nap()).
 */
#define __no_arch_spinlock_redefine
#include <asm-generic/ticket_spinlock.h>

extern int wasm_nappers;	/* the CPUs that sleep, for whatever they wait */

static __always_inline void wasm_spin_unlock(arch_spinlock_t *lock)
{
	u32 val = atomic_read(&lock->val);

	ticket_spin_unlock(lock);
	/* no barrier: who is missed here wakes up after 50 us */
	if (unlikely(READ_ONCE(wasm_nappers)) &&
	    (u16)(val >> 16) != (u16)(val + 1))
		__builtin_wasm_memory_atomic_notify(&lock->val.counter, NR_CPUS);
}

#define arch_spin_is_locked(l)		ticket_spin_is_locked(l)
#define arch_spin_is_contended(l)	ticket_spin_is_contended(l)
#define arch_spin_value_unlocked(l)	ticket_spin_value_unlocked(l)
#define arch_spin_lock(l)		ticket_spin_lock(l)
#define arch_spin_trylock(l)		ticket_spin_trylock(l)
#define arch_spin_unlock(l)		wasm_spin_unlock(l)

#include <asm/qrwlock.h>
#endif
