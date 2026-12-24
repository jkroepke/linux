// SPDX-License-Identifier: GPL-2.0-only
/* ptrace is not there yet: a tracer can attach but reads no registers */

#include <linux/ptrace.h>
#include <linux/regset.h>
#include <linux/elf.h>
#include <linux/sched/task_stack.h>
#include <asm/traps.h>
#include <asm/user.h>

static int genregs_get(struct task_struct *target,
		       const struct user_regset *regset, struct membuf to)
{
	struct pt_regs *regs = task_pt_regs(target);
	struct user_regs_struct u = {
		.bx = regs->bx, .cx = regs->cx, .dx = regs->dx, .si = regs->si,
		.di = regs->di, .bp = regs->bp, .ax = regs->ax, .ds = regs->ds,
		.es = regs->es, .fs = regs->fs, .gs = regs->gs,
		.orig_ax = regs->orig_ax, .ip = regs->ip, .cs = regs->cs,
		.flags = wasm_get_flags(target), .sp = regs->sp, .ss = regs->ss,
	};

	return membuf_write(&to, &u, sizeof(u));
}

static const struct user_regset wasm_regsets[] = {
	{
		USER_REGSET_NOTE_TYPE(PRSTATUS),
		.n		= sizeof(struct user_regs_struct) / sizeof(long),
		.size		= sizeof(long),
		.align		= sizeof(long),
		.regset_get	= genregs_get,
	},
};

static const struct user_regset_view user_wasm_view = {
	.name		= "i386",
	.e_machine	= EM_386,
	.regsets	= wasm_regsets,
	.n		= ARRAY_SIZE(wasm_regsets),
};

const struct user_regset_view *task_user_regset_view(struct task_struct *task)
{
	return &user_wasm_view;
}

void ptrace_disable(struct task_struct *child)
{
}

long arch_ptrace(struct task_struct *child, long request,
		 unsigned long addr, unsigned long data)
{
	return ptrace_request(child, request, addr, data);
}

/* no single step yet */
void user_enable_single_step(struct task_struct *child)
{
}

void user_disable_single_step(struct task_struct *child)
{
}
