/* SPDX-License-Identifier: GPL-2.0 WITH Linux-syscall-note */
#ifndef _UAPI_ASM_WASM_AUXVEC_H
#define _UAPI_ASM_WASM_AUXVEC_H

/* as on x86; the kernel passes neither as long as it has no vdso */
#define AT_SYSINFO		32
#define AT_SYSINFO_EHDR		33

#define AT_VECTOR_SIZE_ARCH	3

#endif
