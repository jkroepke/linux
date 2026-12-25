/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef _ASM_WASM_USERCPU_H
#define _ASM_WASM_USERCPU_H

#include <linux/types.h>

#define WASM_MAX_CPUS	4

#ifdef CONFIG_WASM_USER_CPUS
extern unsigned int wasm_nr_cpus;
struct pt_regs;
struct task_struct;

bool wasm_user_offload(void);
int wasm_user_remote(struct pt_regs *regs);
void wasm_user_ran(u32 instructions);
void wasm_user_poll(void);
struct task_struct *wasm_user_back(void);
bool wasm_user_done(void);
#else
#define wasm_nr_cpus	1U
static inline bool wasm_user_offload(void) { return false; }
static inline int wasm_user_remote(struct pt_regs *regs) { return 0; }
static inline void wasm_user_ran(u32 instructions) { }
static inline void wasm_user_poll(void) { }
static inline bool wasm_user_done(void) { return false; }
#endif

#endif
