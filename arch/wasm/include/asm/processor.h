/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef _ASM_WASM_PROCESSOR_H
#define _ASM_WASM_PROCESSOR_H

#include <linux/types.h>
#include <asm/ptrace.h>
#include <asm/page.h>

/*
 * User space is that of arm64 with 48-bit addresses. The kernel is not in
 * it, so all of the space that four levels of page tables reach is free.
 */
#define TASK_SIZE		(1UL << 48)
#define TASK_SIZE_MAX		TASK_SIZE
#define STACK_TOP		TASK_SIZE
#define STACK_TOP_MAX		STACK_TOP
#define TASK_UNMAPPED_BASE	PAGE_ALIGN(TASK_SIZE / 4)

#ifndef __ASSEMBLER__

struct task_struct;

struct thread_struct {
	/* the stack pointer of the kernel (the shadow stack of wasm) */
	unsigned long	sp;
	/* a kernel thread starts with fn(arg) */
	int		(*kthread_fn)(void *);
	void		*kthread_arg;
	/* a kernel thread that runs its function again, see snapshot.c */
	bool		restarted;
	/* of the last fault, for the signal frame */
	unsigned long	fault_address;
	unsigned long	fault_code;
	/* faults in a row in which user code did not run a single instruction */
	unsigned int	stuck;
#ifdef CONFIG_SMP
	/* the CPU that has the stack of the engine, -1: none */
	int		stack_cpu;
	/* another CPU may go on with kthread_fn, or with user code, on a new stack */
	bool		movable;
#endif
};

#define INIT_THREAD { }
#ifdef CONFIG_SMP
#define wasm_task_movable(p)	((p)->thread.stack_cpu < 0 || READ_ONCE((p)->thread.movable))
int wasm_spread(void);
bool wasm_crowded(int cpu);
void wasm_leave_cpu(int (*fn)(void *), void *arg);
#endif

#define arch_kthread_restarted()	(current->thread.restarted)

#define cpu_relax()	wasm_cpu_relax()
void wasm_cpu_relax(void);

#define task_pt_regs(tsk) \
	((struct pt_regs *)(task_stack_page(tsk) + THREAD_SIZE) - 1)

#define KSTK_EIP(tsk)	(task_pt_regs(tsk)->pc)
#define KSTK_ESP(tsk)	(task_pt_regs(tsk)->sp)

void start_thread(struct pt_regs *regs, unsigned long pc, unsigned long sp);
unsigned long __get_wchan(struct task_struct *p);

#define current_text_addr()	({ (void *)0; })

#endif /* !__ASSEMBLER__ */
#endif
