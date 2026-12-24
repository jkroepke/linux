/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef _ASM_WASM_ELF_H
#define _ASM_WASM_ELF_H

/* User programs are ELF files for arm64 */

#include <asm/ptrace.h>
#include <asm/page.h>
#include <asm/processor.h>

typedef unsigned long elf_greg_t;

#define ELF_NGREG (sizeof(struct user_pt_regs) / sizeof(elf_greg_t))
typedef elf_greg_t elf_gregset_t[ELF_NGREG];
typedef struct user_fpsimd_state elf_fpregset_t;

#define ELF_CLASS	ELFCLASS64
#define ELF_DATA	ELFDATA2LSB
#define ELF_ARCH	EM_AARCH64

#define elf_check_arch(x)	((x)->e_machine == EM_AARCH64)

/* arm64 leaves no register set but x0, which the loader of ld.so ignores */
#define ELF_PLAT_INIT(_r, load_addr)	do { } while (0)

/* as arm64 with 4 KiB pages */
#define ELF_EXEC_PAGESIZE	4096
#define ELF_ET_DYN_BASE		(2 * TASK_SIZE / 3)
#define CORE_DUMP_USE_REGSET

/* what the CPU emulator implements (struct a64_info), kernel/setup.c */
extern unsigned long wasm_elf_hwcap, wasm_elf_hwcap2;
#define ELF_HWCAP		(wasm_elf_hwcap)
#define ELF_HWCAP2		(wasm_elf_hwcap2)
#define ELF_PLATFORM		("aarch64")

#define SET_PERSONALITY(ex) \
	set_personality(PER_LINUX | (current->personality & (~PER_MASK)))

#define WASM_MINSIGSTKSZ	4720
/* the vdso (kernel/vdso.c); two entries: AT_VECTOR_SIZE_ARCH */
#define ARCH_DLINFO							\
do {									\
	NEW_AUX_ENT(AT_SYSINFO_EHDR, current->mm->context.vdso);	\
	NEW_AUX_ENT(AT_MINSIGSTKSZ, WASM_MINSIGSTKSZ);			\
} while (0)

#define ARCH_HAS_SETUP_ADDITIONAL_PAGES 1
struct linux_binprm;
int arch_setup_additional_pages(struct linux_binprm *bprm, int uses_interp);
struct mm_struct;
unsigned long wasm_vdso_map(struct mm_struct *mm);
void wasm_vdso_init(void);

#endif
