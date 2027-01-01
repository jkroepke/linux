/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef _ASM_WASM_QUIET_H
#define _ASM_WASM_QUIET_H

/* kernel/quiet.c: what several CPUs do while there is little to do */

#include <linux/types.h>

#ifdef CONFIG_SMP
#include <linux/percpu-defs.h>

extern bool wasm_quiet;
DECLARE_PER_CPU(u64, wasm_crowd);	/* since when tasks wait for this CPU, or 0 */

void wasm_busy(void);
void wasm_rests(u64 now);
void wasm_rested(u64 since, u64 now);
void wasm_look(void);
int wasm_gather(void);
#else
#define wasm_quiet	false

static inline void wasm_rests(u64 now) { }
static inline void wasm_rested(u64 since, u64 now) { }
#endif

#endif
