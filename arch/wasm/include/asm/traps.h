/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef _ASM_WASM_TRAPS_H
#define _ASM_WASM_TRAPS_H

struct pt_regs;
struct task_struct;

void do_page_fault(struct pt_regs *regs, unsigned long error_code,
		   unsigned long address);
void wasm_do_signal(struct pt_regs *regs);
unsigned long wasm_get_flags(struct task_struct *task);
void wasm_set_flags(struct task_struct *task, unsigned long flags);
void wasm_cpu_set_tls(struct task_struct *task, int idx);
void wasm_cpu_reload_fpu(struct task_struct *task);
void wasm_cpu_init(void);

/* error code of a page fault, as x86 */
#define PF_PROT		1
#define PF_WRITE	2
#define PF_USER		4

#endif
