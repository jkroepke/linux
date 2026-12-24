/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef _ASM_WASM_IRQ_H
#define _ASM_WASM_IRQ_H

/* One bit of wasm_irq_pending per interrupt; the host sets them */
#define NR_IRQS		32
#define WASM_IRQ_CONSOLE	1

#include <asm-generic/irq.h>

void wasm_poll_irqs(void);

#endif
