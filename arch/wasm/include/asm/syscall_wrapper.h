/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * A system call is called through a table of functions of one type: an
 * indirect call in wasm traps unless the type of the function matches. So
 * every system call gets a wrapper that takes its arguments from pt_regs
 * (like arch/x86, whose macros these follow).
 */
#ifndef _ASM_WASM_SYSCALL_WRAPPER_H
#define _ASM_WASM_SYSCALL_WRAPPER_H

struct pt_regs;

long sys_ni_syscall(void);

#define SYSCALL_PT_ARG6(m, t1, t2, t3, t4, t5, t6)			\
	SYSCALL_PT_ARG5(m, t1, t2, t3, t4, t5), m(t6, (regs->bp))
#define SYSCALL_PT_ARG5(m, t1, t2, t3, t4, t5)				\
	SYSCALL_PT_ARG4(m, t1, t2, t3, t4),  m(t5, (regs->di))
#define SYSCALL_PT_ARG4(m, t1, t2, t3, t4)				\
	SYSCALL_PT_ARG3(m, t1, t2, t3),  m(t4, (regs->si))
#define SYSCALL_PT_ARG3(m, t1, t2, t3)					\
	SYSCALL_PT_ARG2(m, t1, t2), m(t3, (regs->dx))
#define SYSCALL_PT_ARG2(m, t1, t2)					\
	SYSCALL_PT_ARG1(m, t1), m(t2, (regs->cx))
#define SYSCALL_PT_ARG1(m, t1) m(t1, (regs->bx))
#define SYSCALL_PT_ARGS(x, ...) SYSCALL_PT_ARG##x(__VA_ARGS__)

#define __SC_WASM_CAST(t, a)						\
	(__typeof(__builtin_choose_expr(__TYPE_IS_L(t), 0, 0U)))	\
	(unsigned int)a

#define SC_WASM_REGS_TO_ARGS(x, ...)					\
	SYSCALL_PT_ARGS(x, __SC_WASM_CAST,				\
			__MAP(x, __SC_TYPE, __VA_ARGS__))

#define __SYSCALL_DEFINEx(x, name, ...)					\
	static long __se_sys##name(__MAP(x,__SC_LONG,__VA_ARGS__));	\
	static inline long __do_sys##name(__MAP(x,__SC_DECL,__VA_ARGS__));\
	long __wasm_sys##name(const struct pt_regs *regs);		\
	long __wasm_sys##name(const struct pt_regs *regs)		\
	{								\
		return __se_sys##name(SC_WASM_REGS_TO_ARGS(x, __VA_ARGS__));\
	}								\
	static long __se_sys##name(__MAP(x,__SC_LONG,__VA_ARGS__))	\
	{								\
		long ret = __do_sys##name(__MAP(x,__SC_CAST,__VA_ARGS__));\
		__MAP(x,__SC_TEST,__VA_ARGS__);				\
		__PROTECT(x, ret,__MAP(x,__SC_ARGS,__VA_ARGS__));	\
		return ret;						\
	}								\
	static inline long __do_sys##name(__MAP(x,__SC_DECL,__VA_ARGS__))

#define SYSCALL_DEFINE0(sname)						\
	SYSCALL_METADATA(_##sname, 0);					\
	static long __do_sys_##sname(void);				\
	long __wasm_sys_##sname(const struct pt_regs *__unused);	\
	long __wasm_sys_##sname(const struct pt_regs *__unused)		\
	{								\
		return __do_sys_##sname();				\
	}								\
	static long __do_sys_##sname(void)

#define COND_SYSCALL(name)						\
	__weak long __wasm_sys_##name(const struct pt_regs *__unused);	\
	__weak long __wasm_sys_##name(const struct pt_regs *__unused)	\
	{								\
		return sys_ni_syscall();				\
	}

/* no compat system calls */
#define COND_SYSCALL_COMPAT(name)

#endif
