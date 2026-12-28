/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef _ASM_WASM_BARRIER_H
#define _ASM_WASM_BARRIER_H
#ifdef CONFIG_SMP
#include <asm/pcpu.h>
/*
 * wasm has one kind of fence and one kind of atomic access, sequentially
 * consistent, and on x86 an engine makes an mfence or an xchg of a fence and
 * of an atomic store. The computer needs less there: only a load can pass a
 * store. What must not move an access either is the compiler of the engine,
 * and an atomic load stops it: it is a plain mov.
 */
extern unsigned int wasm_weak_order;	/* the host is not x86, see setup.c */
#define __wasm_weak_order()						\
({									\
	unsigned int __order;						\
	barrier();							\
	__order = __atomic_load_n(&wasm_weak_order, __ATOMIC_SEQ_CST);	\
	barrier();							\
	__order;							\
})

#define mb()	__atomic_thread_fence(__ATOMIC_SEQ_CST)
#define __smp_mb()							\
do {									\
	if (__wasm_weak_order())					\
		mb();							\
	else								\
		__atomic_exchange_n(&wasm_pcpu()->fence, 0, __ATOMIC_SEQ_CST); \
	barrier();							\
} while (0)
#define __smp_rmb()							\
do {									\
	if (__wasm_weak_order())					\
		mb();							\
} while (0)
#define __smp_wmb()	__smp_rmb()

#define __smp_store_release(p, v)					\
do {									\
	compiletime_assert_atomic_type(*p);				\
	__typeof__(*(p)) *__rel_p = (p);				\
	if (__wasm_weak_order())					\
		__atomic_store_n(__rel_p, v, __ATOMIC_SEQ_CST);		\
	else								\
		WRITE_ONCE(*__rel_p, v);				\
} while (0)
#define __smp_load_acquire(p)						\
({									\
	compiletime_assert_atomic_type(*p);				\
	__typeof__(*(p)) *__acq_p = (p);				\
	__atomic_load_n(__acq_p, __ATOMIC_SEQ_CST);			\
})
/*
 * On Arm an atomic operation of LSE that writes is a full barrier, but a
 * compare and exchange that fails is only a load, and __wake_q_add() needs a
 * barrier just then.
 */
#define __smp_mb__before_atomic()	__smp_rmb()
#define __smp_mb__after_atomic()	__smp_rmb()
#define smp_mb__after_spinlock()	__smp_rmb()

/*
 * A CPU is a thread of the browser, and the thread of the CPU that this one
 * waits for may not run: on a busy computer, or because this CPU has just
 * taken its core. So a wait that lasts gives the core back in between, and an
 * unlock wakes the CPUs that sleep in the row of its lock (asm/spinlock.h):
 * the row is fair, everybody in it waits for the next one to wake up.
 */
#define WASM_SPINS	2000
void wasm_spin_nap(const volatile void *ptr, unsigned long val, int size);
#define smp_cond_load_relaxed(ptr, cond_expr)				\
({									\
	__typeof__(ptr) __PTR = (ptr);					\
	__unqual_scalar_typeof(*ptr) VAL;				\
	unsigned int __spins = 0;					\
	for (;;) {							\
		VAL = READ_ONCE(*__PTR);				\
		if (cond_expr)						\
			break;						\
		cpu_relax();						\
		if (++__spins >= WASM_SPINS) {				\
			wasm_spin_nap(__PTR, (unsigned long)VAL,	\
				      sizeof(*__PTR));			\
			__spins = 0;					\
		}							\
	}								\
	(__typeof__(*ptr))VAL;						\
})
#endif
#include <asm-generic/barrier.h>
#endif
