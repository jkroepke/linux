/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef _ASM_WASM_TRAPS_H
#define _ASM_WASM_TRAPS_H

struct pt_regs;

void wasm_do_signal(struct pt_regs *regs);
void wasm_cpu_init(void);
void wasm_cpu_setup(void);
long wasm_snapshot(struct pt_regs *regs);
void wasm_resume_kernel(void);
extern bool wasm_resume_pending;
/* @access is enum a64_access; @regs is NULL for an access of the kernel */
int wasm_fault(unsigned long address, unsigned int access, struct pt_regs *regs,
	       int *si_code);

extern int show_unhandled_signals;

#endif
