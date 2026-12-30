/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef _ASM_WASM_HOSTDEV_H
#define _ASM_WASM_HOSTDEV_H

/*
 * The devices of the host: what the drivers share. A driver imports its
 * functions from the module "host" itself. No import here suspends: a
 * device that cannot answer at once sets its interrupt later.
 */

#define WASM_HOSTDEV(name) \
	__attribute__((import_module("host"), import_name(#name)))

/* bits of wasm_irq_pending */
#define WASM_IRQ_9P	2
#define WASM_IRQ_NET	3
#define WASM_IRQ_BLK	4
#define WASM_IRQ_POD	5
#define WASM_IRQ_TABFS	6
#define WASM_IRQ_GCM	7

#endif
