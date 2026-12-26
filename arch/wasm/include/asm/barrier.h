/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef _ASM_WASM_BARRIER_H
#define _ASM_WASM_BARRIER_H
#ifdef CONFIG_SMP
/* wasm has one kind of fence and one kind of atomic access: seq_cst */
#define mb()	__atomic_thread_fence(__ATOMIC_SEQ_CST)
#define __smp_store_release(p, v)					\
do {									\
	compiletime_assert_atomic_type(*p);				\
	__typeof__(*(p)) *__rel_p = (p);				\
	__atomic_store_n(__rel_p, v, __ATOMIC_SEQ_CST);			\
} while (0)
#define __smp_load_acquire(p)						\
({									\
	compiletime_assert_atomic_type(*p);				\
	__typeof__(*(p)) *__acq_p = (p);				\
	__atomic_load_n(__acq_p, __ATOMIC_SEQ_CST);				\
})
/* on an Arm host with LSE, too: an atomic operation is a full barrier there */
#define __smp_mb__before_atomic()	barrier()
#define __smp_mb__after_atomic()	barrier()
#define smp_mb__after_spinlock()	mb()
#endif
#include <asm-generic/barrier.h>
#endif
