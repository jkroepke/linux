// SPDX-License-Identifier: GPL-2.0-only
/*
 * set_thread_area() and get_thread_area() of i386 (after arch/x86/kernel/tls.c).
 * The descriptors go into the GDT of the CPU emulator, which user code
 * reads when it loads a segment register.
 */

#include <linux/kernel.h>
#include <linux/errno.h>
#include <linux/sched.h>
#include <linux/syscalls.h>
#include <linux/uaccess.h>
#include <asm/ldt.h>
#include <asm/processor.h>
#include <asm/traps.h>

int wasm_set_thread_area(struct task_struct *p, struct user_desc __user *u_info,
			 int can_allocate);

static bool desc_is_empty(const struct user_desc *info)
{
	/* LDT_empty() and LDT_zero() of x86 */
	if (info->base_addr == 0 && info->limit == 0 && info->contents == 0 &&
	    info->read_exec_only == 1 && info->seg_32bit == 0 &&
	    info->limit_in_pages == 0 && info->seg_not_present == 1 &&
	    info->useable == 0)
		return true;
	return info->base_addr == 0 && info->limit == 0 && info->contents == 0 &&
	       info->read_exec_only == 0 && info->seg_32bit == 0 &&
	       info->limit_in_pages == 0 && info->seg_not_present == 0 &&
	       info->useable == 0;
}

static u64 make_desc(const struct user_desc *info)
{
	u32 a, b;

	if (desc_is_empty(info))
		return 0;
	/* fill_ldt() of x86: a data segment of DPL 3 */
	a = (info->base_addr & 0xffff) << 16 | (info->limit & 0xffff);
	b = (info->base_addr & 0xff000000) | (info->base_addr >> 16 & 0xff) |
	    (info->limit & 0xf0000) |
	    ((info->read_exec_only ^ 1) << 9) | (info->contents << 10) |
	    ((info->seg_not_present ^ 1) << 15) | (info->seg_32bit << 22) |
	    (info->limit_in_pages << 23) | (info->useable << 20) | 0x7000;
	return (u64)b << 32 | a;
}

int wasm_set_thread_area(struct task_struct *p, struct user_desc __user *u_info,
			 int can_allocate)
{
	struct thread_struct *t = &p->thread;
	struct user_desc info;
	int idx;

	if (copy_from_user(&info, u_info, sizeof(info)))
		return -EFAULT;
	if (!desc_is_empty(&info) &&
	    (!info.seg_32bit || info.contents > 1 || info.seg_not_present))
		return -EINVAL;

	idx = info.entry_number;
	if (idx == -1 && can_allocate) {
		for (idx = 0; idx < GDT_ENTRY_TLS_ENTRIES; idx++)
			if (!t->tls_array[idx])
				break;
		if (idx == GDT_ENTRY_TLS_ENTRIES)
			return -ESRCH;
		idx += GDT_ENTRY_TLS_MIN;
		if (put_user(idx, &u_info->entry_number))
			return -EFAULT;
	}
	if (idx < GDT_ENTRY_TLS_MIN || idx > GDT_ENTRY_TLS_MAX)
		return -EINVAL;

	t->tls_array[idx - GDT_ENTRY_TLS_MIN] = make_desc(&info);
	wasm_cpu_set_tls(p, idx);
	return 0;
}

SYSCALL_DEFINE1(set_thread_area, struct user_desc __user *, u_info)
{
	return wasm_set_thread_area(current, u_info, 1);
}

SYSCALL_DEFINE1(get_thread_area, struct user_desc __user *, u_info)
{
	struct user_desc info;
	int idx;
	u64 d;

	if (get_user(idx, &u_info->entry_number))
		return -EFAULT;
	if (idx < GDT_ENTRY_TLS_MIN || idx > GDT_ENTRY_TLS_MAX)
		return -EINVAL;
	d = current->thread.tls_array[idx - GDT_ENTRY_TLS_MIN];

	memset(&info, 0, sizeof(info));
	info.entry_number = idx;
	info.base_addr = (u32)(d >> 16 & 0xffffff) | (u32)(d >> 56) << 24;
	info.limit = (u32)(d & 0xffff) | (u32)(d >> 48 & 0xf) << 16;
	info.seg_32bit = d >> 54 & 1;
	info.contents = d >> 42 & 3;
	info.read_exec_only = !(d >> 41 & 1);
	info.limit_in_pages = d >> 55 & 1;
	info.seg_not_present = !(d >> 47 & 1);
	info.useable = d >> 52 & 1;
	if (copy_to_user(u_info, &info, sizeof(info)))
		return -EFAULT;
	return 0;
}
