/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * A system call is called through a table of functions of one type: an
 * indirect call in wasm traps unless the type of the function matches. So
 * every system call gets a wrapper that takes its arguments from pt_regs
 * (like arch/arm64, whose macros these follow).
 */
#ifndef _ASM_WASM_SYSCALL_WRAPPER_H
#define _ASM_WASM_SYSCALL_WRAPPER_H

#include <asm/ptrace.h>

long sys_ni_syscall(void);

#define SC_WASM_REGS_TO_ARGS(x, ...)				\
	__MAP(x,__SC_ARGS					\
	      ,,regs->orig_x0,,regs->regs[1],,regs->regs[2]	\
	      ,,regs->regs[3],,regs->regs[4],,regs->regs[5])

#define __SYSCALL_DEFINEx(x, name, ...)					\
	long __wasm_sys##name(const struct pt_regs *regs);		\
	static long __se_sys##name(__MAP(x,__SC_LONG,__VA_ARGS__));	\
	static inline long __do_sys##name(__MAP(x,__SC_DECL,__VA_ARGS__));\
	long __wasm_sys##name(const struct pt_regs *regs)		\
	{								\
		return __se_sys##name(SC_WASM_REGS_TO_ARGS(x,__VA_ARGS__));\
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
