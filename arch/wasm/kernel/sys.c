// SPDX-License-Identifier: GPL-2.0-only
/* The system calls that arch/arm64 defines itself */

#include <linux/kernel.h>
#include <linux/syscalls.h>
#include <linux/mm.h>

SYSCALL_DEFINE6(mmap, unsigned long, addr, unsigned long, len,
		unsigned long, prot, unsigned long, flags,
		unsigned long, fd, unsigned long, off)
{
	if (offset_in_page(off) != 0)
		return -EINVAL;

	return ksys_mmap_pgoff(addr, len, prot, flags, fd, off >> PAGE_SHIFT);
}
