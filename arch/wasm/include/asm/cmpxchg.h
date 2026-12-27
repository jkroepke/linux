/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef _ASM_WASM_CMPXCHG_H
#define _ASM_WASM_CMPXCHG_H

#ifdef CONFIG_SMP
#define arch_xchg(ptr, x)						\
	((__typeof__(*(ptr)))__atomic_exchange_n((ptr), (x), __ATOMIC_SEQ_CST))
#define arch_cmpxchg(ptr, o, n) ({					\
	__typeof__(*(ptr)) __cmp_o = (__typeof__(*(ptr)))(o);		\
	__typeof__(*(ptr)) *__cmp_p = (ptr);				\
	__atomic_compare_exchange_n(__cmp_p, &__cmp_o,			\
		(__typeof__(*(ptr)))(n), false,				\
		__ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST);			\
	__cmp_o;							\
})
#else
/* Nothing interrupts wasm code (asm/atomic.h): plain C is atomic */

#define arch_xchg(ptr, x) ({						\
	__typeof__(ptr) __xp = (ptr);					\
	__typeof__(*(ptr)) __xchg_old = *__xp;				\
	*__xp = (x);							\
	__xchg_old;								\
})

#define arch_cmpxchg(ptr, o, n) ({					\
	__typeof__(ptr) __cp = (ptr);					\
	__typeof__(*(ptr)) __cmp_old = *__cp;				\
	if (__cmp_old == (__typeof__(*(ptr)))(o))				\
		*__cp = (n);						\
	__cmp_old;								\
})

#endif

#define arch_cmpxchg_local	arch_cmpxchg
#define arch_cmpxchg64		arch_cmpxchg
#define arch_cmpxchg64_local	arch_cmpxchg

#endif
