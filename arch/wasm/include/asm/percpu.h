/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef _ASM_WASM_PERCPU_H
#define _ASM_WASM_PERCPU_H
#ifdef CONFIG_SMP
#include <asm/pcpu.h>
#define __my_cpu_offset	(wasm_pcpu()->offset)
#endif
#include <asm-generic/percpu.h>
#endif
