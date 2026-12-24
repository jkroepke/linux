/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef _ASM_WASM_DELAY_H
#define _ASM_WASM_DELAY_H

/* There is no hardware to wait for */
static inline void __delay(unsigned long loops) { }
static inline void udelay(unsigned long usecs) { }
static inline void ndelay(unsigned long nsecs) { }
#define ndelay ndelay
static inline void mdelay(unsigned long msecs) { }
#define mdelay mdelay

#endif
