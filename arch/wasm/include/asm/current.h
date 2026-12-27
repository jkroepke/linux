/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef _ASM_WASM_CURRENT_H
#define _ASM_WASM_CURRENT_H

#ifndef __ASSEMBLER__
struct task_struct;
#ifdef CONFIG_SMP
#include <asm/pcpu.h>
#define current	(wasm_pcpu()->current_task)
#define wasm_current	current
#else
extern struct task_struct *wasm_current;
#define current	wasm_current
#endif
#endif

#endif
