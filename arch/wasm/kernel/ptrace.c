// SPDX-License-Identifier: GPL-2.0-only
/* The register sets of arm64 that a debugger and strace use */

#include <linux/ptrace.h>
#include <linux/regset.h>
#include <linux/elf.h>
#include <linux/sched/task_stack.h>
#include <asm/traps.h>
#include <asm/syscall.h>

static int gpr_get(struct task_struct *target, const struct user_regset *regset,
		   struct membuf to)
{
	return membuf_write(&to, &task_pt_regs(target)->user_regs,
			    sizeof(struct user_pt_regs));
}

static int gpr_set(struct task_struct *target, const struct user_regset *regset,
		   unsigned int pos, unsigned int count,
		   const void *kbuf, const void __user *ubuf)
{
	struct pt_regs *regs = task_pt_regs(target);
	struct user_pt_regs new = regs->user_regs;
	int ret;

	ret = user_regset_copyin(&pos, &count, &kbuf, &ubuf, &new, 0, -1);
	if (ret)
		return ret;
	new.pstate &= PSR_USER_MASK;
	regs->user_regs = new;
	return 0;
}

static int fpr_get(struct task_struct *target, const struct user_regset *regset,
		   struct membuf to)
{
	struct pt_regs *regs = task_pt_regs(target);
	struct user_fpsimd_state fp = { };

	memcpy(fp.vregs, regs->cpu.v, sizeof(fp.vregs));
	fp.fpsr = regs->cpu.fpsr;
	fp.fpcr = regs->cpu.fpcr;
	return membuf_write(&to, &fp, sizeof(fp));
}

static int fpr_set(struct task_struct *target, const struct user_regset *regset,
		   unsigned int pos, unsigned int count,
		   const void *kbuf, const void __user *ubuf)
{
	struct pt_regs *regs = task_pt_regs(target);
	struct user_fpsimd_state fp = { };
	int ret;

	memcpy(fp.vregs, regs->cpu.v, sizeof(fp.vregs));
	fp.fpsr = regs->cpu.fpsr;
	fp.fpcr = regs->cpu.fpcr;
	ret = user_regset_copyin(&pos, &count, &kbuf, &ubuf, &fp, 0, -1);
	if (ret)
		return ret;
	memcpy(regs->cpu.v, fp.vregs, sizeof(fp.vregs));
	regs->cpu.fpsr = fp.fpsr;
	regs->cpu.fpcr = fp.fpcr;
	return 0;
}

static int tls_get(struct task_struct *target, const struct user_regset *regset,
		   struct membuf to)
{
	return membuf_store(&to, task_pt_regs(target)->cpu.tpidr);
}

static int tls_set(struct task_struct *target, const struct user_regset *regset,
		   unsigned int pos, unsigned int count,
		   const void *kbuf, const void __user *ubuf)
{
	struct pt_regs *regs = task_pt_regs(target);
	u64 tls = regs->cpu.tpidr;
	int ret;

	ret = user_regset_copyin(&pos, &count, &kbuf, &ubuf, &tls, 0, sizeof(tls));
	if (ret)
		return ret;
	regs->cpu.tpidr = tls;
	return 0;
}

static int system_call_get(struct task_struct *target,
			   const struct user_regset *regset, struct membuf to)
{
	return membuf_store(&to, task_pt_regs(target)->syscallno);
}

static int system_call_set(struct task_struct *target,
			   const struct user_regset *regset,
			   unsigned int pos, unsigned int count,
			   const void *kbuf, const void __user *ubuf)
{
	int syscallno = task_pt_regs(target)->syscallno;
	int ret;

	ret = user_regset_copyin(&pos, &count, &kbuf, &ubuf, &syscallno, 0, -1);
	if (ret)
		return ret;
	task_pt_regs(target)->syscallno = syscallno;
	return 0;
}

static const struct user_regset wasm_regsets[] = {
	{
		USER_REGSET_NOTE_TYPE(PRSTATUS),
		.n = sizeof(struct user_pt_regs) / sizeof(u64),
		.size = sizeof(u64),
		.align = sizeof(u64),
		.regset_get = gpr_get,
		.set = gpr_set,
	},
	{
		USER_REGSET_NOTE_TYPE(PRFPREG),
		.n = sizeof(struct user_fpsimd_state) / sizeof(u32),
		.size = sizeof(u32),
		.align = sizeof(u32),
		.regset_get = fpr_get,
		.set = fpr_set,
	},
	{
		USER_REGSET_NOTE_TYPE(ARM_TLS),
		.n = 1,
		.size = sizeof(void *),
		.align = sizeof(void *),
		.regset_get = tls_get,
		.set = tls_set,
	},
	{
		USER_REGSET_NOTE_TYPE(ARM_SYSTEM_CALL),
		.n = 1,
		.size = sizeof(int),
		.align = sizeof(int),
		.regset_get = system_call_get,
		.set = system_call_set,
	},
};

static const struct user_regset_view user_wasm_view = {
	.name		= "aarch64",
	.e_machine	= EM_AARCH64,
	.regsets	= wasm_regsets,
	.n		= ARRAY_SIZE(wasm_regsets),
};

const struct user_regset_view *task_user_regset_view(struct task_struct *task)
{
	return &user_wasm_view;
}

void ptrace_disable(struct task_struct *child)
{
	user_disable_single_step(child);
}

long arch_ptrace(struct task_struct *child, long request,
		 unsigned long addr, unsigned long data)
{
	return ptrace_request(child, request, addr, data);
}

/* The CPU emulator runs one instruction per call (A64_RUN_STEP) */
void user_enable_single_step(struct task_struct *child)
{
	set_tsk_thread_flag(child, TIF_SINGLESTEP);
}

void user_disable_single_step(struct task_struct *child)
{
	clear_tsk_thread_flag(child, TIF_SINGLESTEP);
}
