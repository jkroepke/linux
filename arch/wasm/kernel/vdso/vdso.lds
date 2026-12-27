/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * The vdso: one read-only segment that the kernel maps after the page with
 * its data.
 */
OUTPUT_FORMAT("elf64-littleaarch64")
OUTPUT_ARCH(aarch64)

PHDRS
{
	text	PT_LOAD		FLAGS(5) FILEHDR PHDRS;
	dynamic	PT_DYNAMIC	FLAGS(4);
}

VERSION
{
	LINUX_2.6.39 {
	global:
		__kernel_rt_sigreturn;
		__kernel_gettimeofday;
		__kernel_clock_gettime;
		__kernel_clock_getres;
	local: *;
	};
}

SECTIONS
{
	PROVIDE_HIDDEN(_vdso_data = . - 4096);
	. = SIZEOF_HEADERS;

	.hash		: { *(.hash) }		:text
	.gnu.hash	: { *(.gnu.hash) }
	.dynsym		: { *(.dynsym) }
	.dynstr		: { *(.dynstr) }
	.gnu.version	: { *(.gnu.version) }
	.gnu.version_d	: { *(.gnu.version_d) }
	.dynamic	: { *(.dynamic) }	:text :dynamic
	.rodata		: { *(.rodata*) }	:text
	. = ALIGN(16);
	.text		: { *(.text*) }		:text =0xd503201f

	/DISCARD/	: {
		*(.note.*) *(.comment) *(.eh_frame*) *(.ARM.attributes)
		*(.data*) *(.bss*) *(.got*) *(.plt*) *(.rela*)
	}
}
