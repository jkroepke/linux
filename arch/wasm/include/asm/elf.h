/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef _ASM_WASM_ELF_H
#define _ASM_WASM_ELF_H

/* User programs are ELF files for i386 */

#include <asm/ptrace.h>
#include <asm/user.h>
#include <asm/page.h>

typedef unsigned long elf_greg_t;

#define ELF_NGREG (sizeof(struct user_regs_struct) / sizeof(elf_greg_t))
typedef elf_greg_t elf_gregset_t[ELF_NGREG];

/* FXSAVE image */
typedef struct { unsigned char fx[512]; } elf_fpregset_t;

#define R_386_NONE	0
#define R_386_32	1
#define R_386_PC32	2

#define ELF_CLASS	ELFCLASS32
#define ELF_DATA	ELFDATA2LSB
#define ELF_ARCH	EM_386

#define elf_check_arch(x) \
	(((x)->e_machine == EM_386) || ((x)->e_machine == EM_486))

/* What the kernel of i386 leaves in the registers of a new program */
#define ELF_PLAT_INIT(_r, load_addr)		\
	do {					\
	_r->bx = 0; _r->cx = 0; _r->dx = 0;	\
	_r->si = 0; _r->di = 0; _r->bp = 0;	\
	_r->ax = 0;				\
} while (0)

#define ELF_EXEC_PAGESIZE	4096
#define ELF_ET_DYN_BASE		(TASK_SIZE / 3 * 2)
#define CORE_DUMP_USE_REGSET

/* CPUID 1 EDX of the CPU emulator: wasm_elf_hwcap (kernel/setup.c) */
extern unsigned long wasm_elf_hwcap;
#define ELF_HWCAP		(wasm_elf_hwcap)
#define ELF_PLATFORM		("i686")

#define SET_PERSONALITY(ex) \
	set_personality(PER_LINUX | (current->personality & (~PER_MASK)))

#endif
