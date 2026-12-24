// SPDX-License-Identifier: GPL-2.0-only
/* The system call table of i386 (syscalls/syscall.tbl is that of arch/x86) */

#include <linux/syscalls.h>
#include <asm/syscall.h>

#define __SYSCALL_WITH_COMPAT(nr, native, compat)	__SYSCALL(nr, native)
#define __SYSCALL_NORETURN				__SYSCALL

#define __SYSCALL(nr, sym) long __wasm_##sym(const struct pt_regs *);
#include <asm/syscall_table_32.h>
#undef __SYSCALL

long __wasm_sys_ni_syscall(const struct pt_regs *regs);
long __wasm_sys_ni_syscall(const struct pt_regs *regs)
{
	return -ENOSYS;
}

#define __SYSCALL(nr, sym) [nr] = __wasm_##sym,
const sys_call_ptr_t sys_call_table[__NR_syscalls] = {
	[0 ... __NR_syscalls - 1] = __wasm_sys_ni_syscall,
#include <asm/syscall_table_32.h>
};
