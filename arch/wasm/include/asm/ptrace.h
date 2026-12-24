/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef _ASM_WASM_PTRACE_H
#define _ASM_WASM_PTRACE_H

#include <uapi/asm/ptrace.h>

#ifndef __ASSEMBLER__

#include <linux/compiler.h>
#include <asm/a64_cpu.h>

/*
 * The registers of the user program. The CPU emulator works on them where
 * they are (struct a64_regs: the general registers in the layout of struct
 * user_pt_regs of arm64, then TPIDR_EL0 and the FPSIMD state), so nothing
 * is copied when user code stops or goes on, at a task switch or at fork.
 */
struct pt_regs {
	union {
		struct a64_regs cpu;
		struct user_pt_regs user_regs;
		struct {
			u64 regs[31];
			u64 sp;
			u64 pc;
			u64 pstate;
		};
	};
	u64 orig_x0;
	s32 syscallno;
	u32 unused;
} __aligned(16);

/* syscallno of a task that is not in a system call */
#define NO_SYSCALL	(-1)

/* what user space may set in pstate: the flags; all else is 0 (EL0t) */
#define PSR_USER_MASK	(PSR_N_BIT | PSR_Z_BIT | PSR_C_BIT | PSR_V_BIT)

#define MAX_REG_OFFSET	offsetof(struct pt_regs, pstate)

/*
 * Only user code has registers. The timer interrupt passes
 * wasm_kernel_regs when it is taken (polled) in the kernel.
 */
extern struct pt_regs wasm_kernel_regs;
#define user_mode(regs)			((regs) != &wasm_kernel_regs)
#define instruction_pointer(regs)	((regs)->pc)
#define user_stack_pointer(regs)	((regs)->sp)
#define frame_pointer(regs)		((regs)->regs[29])
#define profile_pc(regs)		instruction_pointer(regs)
#define current_pt_regs()		task_pt_regs(current)

static inline void instruction_pointer_set(struct pt_regs *regs, unsigned long val)
{
	regs->pc = val;
}

static inline unsigned long regs_return_value(struct pt_regs *regs)
{
	return regs->regs[0];
}

static inline void regs_set_return_value(struct pt_regs *regs, unsigned long rc)
{
	regs->regs[0] = rc;
}

static inline bool in_syscall(struct pt_regs const *regs)
{
	return regs->syscallno != NO_SYSCALL;
}

static inline void forget_syscall(struct pt_regs *regs)
{
	regs->syscallno = NO_SYSCALL;
}

#define arch_has_single_step()	1

#endif /* !__ASSEMBLER__ */
#endif
