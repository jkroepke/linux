/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef _ASM_WASM_UNISTD_H
#define _ASM_WASM_UNISTD_H

#include <uapi/asm/unistd.h>

#define NR_syscalls (__NR_syscalls)

/* as arch/arm64 */
#define __ARCH_WANT_SYS_CLONE
#define __ARCH_WANT_NEW_STAT

#endif
