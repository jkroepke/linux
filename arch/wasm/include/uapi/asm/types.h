/* SPDX-License-Identifier: GPL-2.0 WITH Linux-syscall-note */
#ifndef _UAPI_ASM_WASM_TYPES_H
#define _UAPI_ASM_WASM_TYPES_H

/*
 * User space is i386, where a 64-bit integer in a struct is aligned to 4
 * bytes. clang aligns it to 8 for wasm32, so the types of the kernel say it.
 */
#if defined(__KERNEL__) && !defined(__ASSEMBLY__)
#define __kernel_ll_attr	__attribute__((aligned(4)))
#endif

#include <asm-generic/types.h>

#endif
