/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef _ASM_WASM_HOST_H
#define _ASM_WASM_HOST_H

/*
 * What the kernel imports from its host (JavaScript). Only the imports
 * marked "suspends" may return a promise: the host wraps them in
 * WebAssembly.Suspending. All others answer at once.
 */

#include <linux/types.h>

struct task_struct;

#define WASM_HOST(name) \
	__attribute__((import_module("host"), import_name(#name)))

/* console output; fd 1 is the console, 2 is for the text of a panic */
WASM_HOST(write) void wasm_host_write(int fd, const char *s, unsigned long len);
/* console input, without waiting: the number of bytes read */
WASM_HOST(read) int wasm_host_read(char *buf, int len);
/* monotonic clock and wall clock, in milliseconds */
WASM_HOST(now) double wasm_host_now(void);
WASM_HOST(realtime) double wasm_host_realtime(void);
WASM_HOST(random) void wasm_host_random(void *buf, unsigned long len);
/* 0 power off, 1 halt, 2 restart, 3 panic. Does not return. */
WASM_HOST(exit) void wasm_host_exit(int how);
/* instantiates the modules that the JIT of the CPU emulator has queued */
WASM_HOST(jit) void wasm_host_jit(void);

/*
 * Suspends. The stack of the caller is parked as that of @prev, and the
 * stack of @next goes on: a parked one returns from its own call of
 * switch_to, a new task starts in the export wasm_task_entry().
 */
WASM_HOST(switch_to) void wasm_host_switch(struct task_struct *prev,
					   struct task_struct *next);
/*
 * The same for a caller that has exited (entry.S): the host unwinds the stack
 * of the caller instead of parking it, so the engine can use it again. Does
 * not return.
 */
/* the stack of a task that never ran, or was parked, can be dropped */
WASM_HOST(task_free) void wasm_host_task_free(struct task_struct *task);
/*
 * Suspends until the host sets a bit of wasm_irq_pending, at most @ms
 * milliseconds (negative: no limit).
 */
WASM_HOST(idle) void wasm_host_idle(double ms);
/* Suspends for one turn of the event loop of the host */
WASM_HOST(yield) void wasm_host_yield(void);

/* kernel/entry.S */
unsigned long wasm_get_sp(void);

/* kernel/time.c */
u64 wasm_clock_ns(void);
void wasm_timer_poll(void);
s64 wasm_timer_sleep_ms(void);

/* kernel/irq.c */
extern unsigned long wasm_irq_pending;
void wasm_do_irqs(void);

/* kernel/traps.c */
void wasm_user_loop(void) __noreturn;
void wasm_cpu_drop(struct task_struct *task);
void wasm_cpu_save_fpu(struct task_struct *task);

#endif
