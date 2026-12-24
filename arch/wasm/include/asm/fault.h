/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef _ASM_WASM_FAULT_H
#define _ASM_WASM_FAULT_H

struct pt_regs;

int wasm_fault(unsigned long address, bool write, struct pt_regs *regs,
	       int *si_code);

#endif
