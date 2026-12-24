/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef _ASM_WASM_PROCESSOR_H
#define _ASM_WASM_PROCESSOR_H

#include <linux/types.h>
#include <asm/ptrace.h>
#include <asm/page.h>

/* User space is that of i386 with a 3G/1G split, without the kernel in it */
#define TASK_SIZE		0xC0000000UL
#define TASK_SIZE_MAX		TASK_SIZE
#define STACK_TOP		TASK_SIZE
#define STACK_TOP_MAX		STACK_TOP
#define TASK_UNMAPPED_BASE	PAGE_ALIGN(TASK_SIZE / 3)

#define GDT_ENTRY_TLS_MIN	6
#define GDT_ENTRY_TLS_ENTRIES	3
#define GDT_ENTRY_TLS_MAX	(GDT_ENTRY_TLS_MIN + GDT_ENTRY_TLS_ENTRIES - 1)
#define __USER_CS		0x73
#define __USER_DS		0x7b

#ifndef __ASSEMBLER__

struct task_struct;

struct thread_struct {
	/* the stack pointer of the kernel (the shadow stack of wasm) */
	unsigned long	sp;
	/* a kernel thread starts with fn(arg) */
	int		(*kthread_fn)(void *);
	void		*kthread_arg;
	/* set_thread_area: the descriptors of GDT entries 6 to 8 */
	u64		tls_array[GDT_ENTRY_TLS_ENTRIES];
	unsigned long	fsbase, gsbase;
	/* page fault state for signals */
	unsigned long	cr2;
	unsigned long	trap_nr;
	unsigned long	error_code;
	/* FXSAVE image; valid unless this task owns the FPU of the emulator */
	bool		fx_valid;
	/* pt_regs has eflags that the emulator does not have */
	bool		flags_dirty;
	u8		fx[512] __aligned(16);
};

#define INIT_THREAD { }

#define cpu_relax()	wasm_cpu_relax()
void wasm_cpu_relax(void);

#define task_pt_regs(tsk) \
	((struct pt_regs *)(task_stack_page(tsk) + THREAD_SIZE) - 1)

#define KSTK_EIP(tsk)	(task_pt_regs(tsk)->ip)
#define KSTK_ESP(tsk)	(task_pt_regs(tsk)->sp)

void start_thread(struct pt_regs *regs, unsigned long ip, unsigned long sp);
unsigned long __get_wchan(struct task_struct *p);


#define current_text_addr()	({ (void *)0; })

#endif /* !__ASSEMBLER__ */
#endif
