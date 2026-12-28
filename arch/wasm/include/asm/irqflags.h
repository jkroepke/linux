/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef _ASM_WASM_IRQFLAGS_H
#define _ASM_WASM_IRQFLAGS_H

/*
 * Nothing interrupts wasm code. Interrupts are polled where the kernel can
 * take them (idle, the end of a slice of user code, cpu_relax()), and only
 * while this flag says that they are enabled.
 *
 * Kernel code that loops until a timer has run (jiffies, the entropy of the
 * first getrandom()) would wait forever: so every WASM_IRQ_POLL times that
 * interrupts are enabled, the clock and the pending interrupts are looked at
 * there, which is where a CPU would take an interrupt that came meanwhile.
 */
#ifdef CONFIG_SMP
#include <asm/pcpu.h>
#define wasm_irq_enabled	(wasm_pcpu()->irq_enabled)
#define wasm_irq_count		(wasm_pcpu()->irq_count)
#define wasm_cond_count	(wasm_pcpu()->cond_count)
#define wasm_ipi_waits()	(*(volatile unsigned int *)wasm_pcpu()->pending)
#else
extern unsigned long wasm_irq_enabled;
extern unsigned long wasm_irq_count;
extern unsigned long wasm_cond_count;
#define wasm_ipi_waits()	0
#endif
void wasm_irq_poll(void);

#define WASM_IRQ_POLL	256

static inline unsigned long arch_local_save_flags(void)
{
	return wasm_irq_enabled;
}

static inline void arch_local_irq_enable(void)
{
	wasm_irq_enabled = 1;
	if (__builtin_expect(++wasm_irq_count >= WASM_IRQ_POLL || wasm_ipi_waits(), 0))
		wasm_irq_poll();
}

static inline void arch_local_irq_restore(unsigned long flags)
{
	if (flags)
		arch_local_irq_enable();
	else
		wasm_irq_enabled = 0;
}

static inline void arch_local_irq_disable(void)
{
	wasm_irq_enabled = 0;
}

static inline unsigned long arch_local_irq_save(void)
{
	unsigned long flags = wasm_irq_enabled;

	wasm_irq_enabled = 0;
	return flags;
}

static inline int arch_irqs_disabled_flags(unsigned long flags)
{
	return !flags;
}

static inline int arch_irqs_disabled(void)
{
	return !wasm_irq_enabled;
}

/*
 * need_resched(). A loop that enables no interrupts and only asks there never
 * sees the tick, which sets the flag: it would hold the CPU until it ends. So
 * this is a place that polls, too.
 */
static inline void wasm_resched_poll(void)
{
	if (wasm_irq_enabled)
		arch_local_irq_enable();
}

/* cond_resched(). It may sleep, so the host can get a turn as well */
#define WASM_COND_POLL	64
void wasm_cond_poll(void);

static inline void wasm_cond_resched(void)
{
	wasm_resched_poll();
	if (__builtin_expect(++wasm_cond_count >= WASM_COND_POLL, 0))
		wasm_cond_poll();
}

#endif
