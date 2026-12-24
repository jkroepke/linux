// SPDX-License-Identifier: GPL-2.0-only

#include <linux/init.h>
#include <linux/mm.h>
#include <linux/memblock.h>
#include <linux/initrd.h>
#include <asm/pgtable.h>
#include <asm/sections.h>

/* never loaded: the kernel has no address space with page tables */
pgd_t swapper_pg_dir[PTRS_PER_PGD] __page_aligned_bss;

void __init arch_zone_limits_init(unsigned long *max_zone_pfns)
{
	max_zone_pfns[ZONE_NORMAL] = max_low_pfn;
}

void __init paging_init(void)
{
}

/* Every valid entry is readable, so there is no execute-only mapping */
static const pgprot_t protection_map[16] = {
	[VM_NONE]					= PAGE_NONE,
	[VM_READ]					= PAGE_READONLY,
	[VM_WRITE]					= PAGE_READONLY,
	[VM_WRITE | VM_READ]				= PAGE_READONLY,
	[VM_EXEC]					= PAGE_READEXEC,
	[VM_EXEC | VM_READ]				= PAGE_READEXEC,
	[VM_EXEC | VM_WRITE]				= PAGE_READEXEC,
	[VM_EXEC | VM_WRITE | VM_READ]			= PAGE_READEXEC,
	[VM_SHARED]					= PAGE_NONE,
	[VM_SHARED | VM_READ]				= PAGE_READONLY,
	[VM_SHARED | VM_WRITE]				= PAGE_SHARED,
	[VM_SHARED | VM_WRITE | VM_READ]		= PAGE_SHARED,
	[VM_SHARED | VM_EXEC]				= PAGE_READEXEC,
	[VM_SHARED | VM_EXEC | VM_READ]			= PAGE_READEXEC,
	[VM_SHARED | VM_EXEC | VM_WRITE]		= PAGE_SHAREDEXEC,
	[VM_SHARED | VM_EXEC | VM_WRITE | VM_READ]	= PAGE_SHAREDEXEC
};
DECLARE_VM_GET_PAGE_PROT

/* init code is wasm functions, and the init data is too scattered to free */
void free_initmem(void)
{
}
