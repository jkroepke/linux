/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef _ASM_WASM_MMU_H
#define _ASM_WASM_MMU_H

typedef struct {
	/* generation << 16 | ASID of the CPU emulator; 0: none yet (mm/tlb.c) */
	unsigned long	id;
	/* the page with the return of signal handlers (kernel/signal.c) */
	unsigned long	sigpage;
	/* the image of the vdso (kernel/vdso.c) */
	unsigned long	vdso;
} mm_context_t;

#endif
