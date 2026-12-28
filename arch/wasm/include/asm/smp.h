/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef _ASM_WASM_SMP_H
#define _ASM_WASM_SMP_H
#ifdef CONFIG_SMP
#include <asm/pcpu.h>
struct cpumask;
void wasm_smp_init(void);
#define raw_smp_processor_id()	(wasm_pcpu()->cpu)
void arch_send_call_function_single_ipi(int cpu);
void arch_send_call_function_ipi_mask(const struct cpumask *mask);
#endif
#endif
