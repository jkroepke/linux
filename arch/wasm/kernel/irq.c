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
#include <asm/usercpu.h>

unsigned long wasm_irq_enabled;
__visible unsigned long wasm_irq_pending;

/* called with interrupts off */
void wasm_do_irqs(void)
{
	unsigned long pending = wasm_irq_pending;

	wasm_user_poll();
	if (likely(!pending))
		return;
	wasm_irq_pending = 0;

	irq_enter();
	while (pending) {
		int irq = __ffs(pending);

		pending &= pending - 1;
		generic_handle_irq(irq);
	}
	irq_exit();
}

unsigned long wasm_irq_count;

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
