/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef _ASM_WASM_ATOMIC_H
#define _ASM_WASM_ATOMIC_H

#ifdef CONFIG_SMP
#include <linux/compiler.h>
#include <linux/types.h>
#include <asm/cmpxchg.h>

#define ATOMIC_OPS(pfx, type)						\
static __always_inline type arch_##pfx##_read(const pfx##_t *v)		\
{ return READ_ONCE(v->counter); }					\
static __always_inline void arch_##pfx##_set(pfx##_t *v, type i)	\
{ WRITE_ONCE(v->counter, i); }						\
static __always_inline type arch_##pfx##_xchg(pfx##_t *v, type new)	\
{ return __atomic_exchange_n(&v->counter, new, __ATOMIC_SEQ_CST); }	\
static __always_inline type						\
arch_##pfx##_cmpxchg(pfx##_t *v, type old, type new)			\
{ return __sync_val_compare_and_swap(&v->counter, old, new); }

#define ATOMIC_OP(pfx, type, op, c_op)					\
static __always_inline void arch_##pfx##_##op(type i, pfx##_t *v)	\
{ __atomic_fetch_##op(&v->counter, i, __ATOMIC_SEQ_CST); }		\
static __always_inline type						\
arch_##pfx##_fetch_##op(type i, pfx##_t *v)				\
{ return __atomic_fetch_##op(&v->counter, i, __ATOMIC_SEQ_CST); }

#define ATOMIC_OP_RETURN(pfx, type, op, c_op)				\
static __always_inline type						\
arch_##pfx##_##op##_return(type i, pfx##_t *v)				\
{ return __atomic_fetch_##op(&v->counter, i, __ATOMIC_SEQ_CST) c_op i; }
#else
/*
 * One CPU, and nothing interrupts wasm code: interrupts are polled
 * (asm/irqflags.h). Every sequence of plain operations is atomic.
 */

#include <linux/types.h>
#include <asm/cmpxchg.h>

#define ATOMIC_OPS(pfx, type)						\
static __always_inline type arch_##pfx##_read(const pfx##_t *v)		\
{									\
	return v->counter;						\
}									\
static __always_inline void arch_##pfx##_set(pfx##_t *v, type i)	\
{									\
	v->counter = i;							\
}									\
static __always_inline type arch_##pfx##_xchg(pfx##_t *v, type new)	\
{									\
	type old = v->counter;						\
	v->counter = new;						\
	return old;							\
}									\
static __always_inline type						\
arch_##pfx##_cmpxchg(pfx##_t *v, type old, type new)			\
{									\
	type cur = v->counter;						\
	if (cur == old)							\
		v->counter = new;					\
	return cur;							\
}

#define ATOMIC_OP(pfx, type, op, c_op)					\
static __always_inline void arch_##pfx##_##op(type i, pfx##_t *v)	\
{									\
	v->counter c_op i;						\
}									\
static __always_inline type						\
arch_##pfx##_fetch_##op(type i, pfx##_t *v)				\
{									\
	type old = v->counter;						\
	v->counter c_op i;						\
	return old;							\
}

#define ATOMIC_OP_RETURN(pfx, type, op, c_op)				\
static __always_inline type						\
arch_##pfx##_##op##_return(type i, pfx##_t *v)				\
{									\
	return v->counter c_op i;					\
}

#endif /* CONFIG_SMP */

#ifdef CONFIG_SMP
#define WASM_ADD +
#define WASM_SUB -
#else
#define WASM_ADD +=
#define WASM_SUB -=
#endif

#define ATOMIC_ALL(pfx, type)			\
	ATOMIC_OPS(pfx, type)			\
	ATOMIC_OP(pfx, type, add, +=)		\
	ATOMIC_OP(pfx, type, sub, -=)		\
	ATOMIC_OP(pfx, type, and, &=)		\
	ATOMIC_OP(pfx, type, or, |=)		\
	ATOMIC_OP(pfx, type, xor, ^=)		\
	ATOMIC_OP_RETURN(pfx, type, add, WASM_ADD)	\
	ATOMIC_OP_RETURN(pfx, type, sub, WASM_SUB)

ATOMIC_ALL(atomic, int)
ATOMIC_ALL(atomic64, s64)

#define arch_atomic_read		arch_atomic_read
#define arch_atomic_set			arch_atomic_set
#define arch_atomic_xchg		arch_atomic_xchg
#define arch_atomic_cmpxchg		arch_atomic_cmpxchg
#define arch_atomic_add_return		arch_atomic_add_return
#define arch_atomic_sub_return		arch_atomic_sub_return
#define arch_atomic_fetch_add		arch_atomic_fetch_add
#define arch_atomic_fetch_sub		arch_atomic_fetch_sub
#define arch_atomic_fetch_and		arch_atomic_fetch_and
#define arch_atomic_fetch_or		arch_atomic_fetch_or
#define arch_atomic_fetch_xor		arch_atomic_fetch_xor

#define ATOMIC64_INIT(i)		{ (i) }
#define arch_atomic64_read		arch_atomic64_read
#define arch_atomic64_set		arch_atomic64_set
#define arch_atomic64_xchg		arch_atomic64_xchg
#define arch_atomic64_cmpxchg		arch_atomic64_cmpxchg
#define arch_atomic64_add_return	arch_atomic64_add_return
#define arch_atomic64_sub_return	arch_atomic64_sub_return
#define arch_atomic64_fetch_add		arch_atomic64_fetch_add
#define arch_atomic64_fetch_sub		arch_atomic64_fetch_sub
#define arch_atomic64_fetch_and		arch_atomic64_fetch_and
#define arch_atomic64_fetch_or		arch_atomic64_fetch_or
#define arch_atomic64_fetch_xor		arch_atomic64_fetch_xor

#undef ATOMIC_ALL
#undef WASM_ADD
#undef WASM_SUB
#undef ATOMIC_OP_RETURN
#undef ATOMIC_OP
#undef ATOMIC_OPS

#endif
