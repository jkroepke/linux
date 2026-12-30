/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef _ASM_WASM_HOST_H
#define _ASM_WASM_HOST_H

/*
 * What the kernel imports from its host (JavaScript). Only the imports
 * marked "suspends" may return a promise: the host wraps them in
 * WebAssembly.Suspending. All others answer at once.
 */

#include <linux/atomic.h>
#include <linux/types.h>

struct task_struct;

#define WASM_HOST(name) \
	__attribute__((import_module("host"), import_name(#name)))

/*
 * A pointer is an i32 for the host, although the kernel is built as wasm64:
 * its memory has 32-bit addresses once the module is lowered, and an i64
 * would be a BigInt in JavaScript.
 */
typedef u32 wasm_ptr_t;
#define WASM_PTR(p)	((wasm_ptr_t)(unsigned long)(p))

/* console output; fd 1 is the console, 2 is for the text of a panic */
WASM_HOST(write) void wasm_host_write(int fd, wasm_ptr_t s, u32 len);
/* console input, without waiting: the number of bytes read */
WASM_HOST(read) int wasm_host_read(wasm_ptr_t buf, int len);
/* monotonic clock and wall clock, in milliseconds */
WASM_HOST(now) double wasm_host_now(void);
WASM_HOST(realtime) double wasm_host_realtime(void);
WASM_HOST(random) void wasm_host_random(wasm_ptr_t buf, u32 len);
/* 0 power off, 1 halt, 2 restart, 3 panic. Does not return. */
WASM_HOST(exit) void wasm_host_exit(int how);
/* saves the memory for wasm_resume(); the kernel that calls it ends here */
WASM_HOST(snapshot) void wasm_host_snapshot(void);

/*
 * Suspends. The stack of the caller is parked as that of @prev, and the
 * stack of @next goes on: a parked one returns from its own call of
 * switch_to, a new task starts in the export wasm_task_entry().
 */
WASM_HOST(switch_to) void wasm_host_switch(wasm_ptr_t prev, wasm_ptr_t next);
/*
 * The same for a caller that has exited (entry.S): the host unwinds the stack
 * of the caller instead of parking it, so the engine can use it again. Does
 * not return.
 */
WASM_HOST(switch_last) void wasm_host_switch_last(wasm_ptr_t next);
/* the stack of a task that never ran, or was parked, can be dropped */
WASM_HOST(task_free) void wasm_host_task_free(wasm_ptr_t task);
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
void wasm_timer_start(void);
void wasm_timer_poll(bool user);
s64 wasm_timer_sleep_ms(void);

/* kernel/irq.c */
#ifdef CONFIG_SMP
/* a word per CPU, 64 bytes apart */
extern u32 wasm_irq_pending[];
#define WASM_PENDING(cpu)	(&wasm_irq_pending[(cpu) * 16])
/* the host starts CPU @cpu: it calls the export wasm_secondary() there */
WASM_HOST(cpu_start) void wasm_host_cpu_start(u32 cpu);
/* CPU 0: runs the calls of the host that other CPUs wait for */
WASM_HOST(serve) void wasm_host_serve(void);
extern u32 wasm_host_calls;
#else
extern unsigned long wasm_irq_pending;
#endif
void wasm_do_irqs(void);

/* kernel/traps.c */
void wasm_user_loop(void) __noreturn;
void wasm_idle(s64 ms);
extern atomic_t wasm_host_owes;
extern struct task_struct *wasm_host_asker;

#endif
