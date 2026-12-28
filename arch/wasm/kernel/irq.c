// SPDX-License-Identifier: GPL-2.0-only
/*
 * Interrupts are bits that the host sets in wasm_irq_pending while the
 * kernel is suspended (idle, a yield). The kernel looks at them where it can
 * take an interrupt: wasm_do_irqs().
 */

#include <linux/init.h>
#include <linux/interrupt.h>
#include <linux/irq.h>
#include <linux/hardirq.h>
#include <linux/seq_file.h>
#include <asm/host.h>
#include <asm/irq_regs.h>
#include <asm/cpu.h>
#include <linux/smp.h>
#include <linux/sched.h>

#ifdef CONFIG_SMP
__visible u32 wasm_irq_pending[NR_CPUS * 16] __aligned(64);
__visible u32 wasm_host_calls __aligned(64);
#else
unsigned long wasm_irq_enabled;
__visible unsigned long wasm_irq_pending;
#endif

/* called with interrupts off */
void wasm_do_irqs(void)
{
#ifdef CONFIG_SMP
	struct wasm_pcpu *me = wasm_pcpu();
	unsigned long pending;

	if (me->info && READ_ONCE(me->info->pending)) {
		WRITE_ONCE(me->info->pending, 0);
		/* send_ipi() sets the bits first: they are there if it sets this again */
		smp_mb();
	}
	if (!me->cpu && READ_ONCE(wasm_host_calls))
		wasm_host_serve();
	if (likely(!READ_ONCE(*me->pending)))
		return;
	pending = __atomic_exchange_n(me->pending, 0, __ATOMIC_SEQ_CST);
	if (pending & BIT(WASM_IPI_RESCHED))
		scheduler_ipi();
	if (pending & BIT(WASM_IPI_CALL)) {
		irq_enter();
		generic_smp_call_function_interrupt();
		irq_exit();
	}
	pending &= ~(unsigned long)WASM_IPI_MASK;
	if (!pending)
		return;
#else
	unsigned long pending = wasm_irq_pending;

	if (likely(!pending))
		return;
	wasm_irq_pending = 0;
#endif

	irq_enter();
	while (pending) {
		int irq = __ffs(pending);

		pending &= pending - 1;
		generic_handle_irq(irq);
	}
	irq_exit();
}

#ifndef CONFIG_SMP
unsigned long wasm_irq_count;
unsigned long wasm_cond_count;
#endif

/* interrupts were just enabled (asm/irqflags.h) */
void wasm_irq_poll(void)
{
	wasm_irq_count = 0;
	wasm_irq_enabled = 0;
	wasm_timer_poll(false);
	wasm_do_irqs();
	wasm_irq_enabled = 1;
}

void __init init_IRQ(void)
{
	int irq;

	for (irq = 0; irq < NR_IRQS; irq++)
		irq_set_chip_and_handler(irq, &dummy_irq_chip, handle_simple_irq);
}
